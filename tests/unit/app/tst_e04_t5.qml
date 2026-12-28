import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiSymmetryReference 1.0
import "E04Review.js" as Review
import "UiInteraction.js" as Ui

//  gates 3–5: live crysta API for every CLI project, file-declared model
// identities for fitting-mode filtering. No app output supplies symmetry expectations.
TestCase {
    id: test
    name: "E04T5Symmetry"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    Component {
        id: fields
        CellGroup {}
    }
    Component {
        id: sites
        AtomSitesGroup {}
    }
    Component {
        id: listing
        ParametersGroup {}
    }
    property var widgets: []

    function init() {
        Session.closeProject();
        widgets = [];
        appWindow = application.createObject(null);
        verify(appWindow !== null, " gate 3 production app window exists");
    }
    function cleanup() {
        Probe.clearWatches();
        widgets.forEach(item => item.destroy());
        Session.closeProject();
        appWindow.destroy();
    }
    function open(path) {
        Session.openProject(Probe.repoUrl(path));
        verify(Session.hasProject, " gate 3 CLI project opens: " + Session.lastError);
    }
    function cases() {
        const result = SymmetryOracle.projects();
        verify(result.length > 0, " gate 3 CLI reference inventory is nonempty");
        return result;
    }
    function key(row) {
        return row.category + "/" + row.row + "/" + row.name;
    }
    function structureKey(block, row) {
        return block + "/" + key(row);
    }
    function sourceStructures(directory) {
        const structures = SymmetryOracle.structures(directory);
        verify(structures.length > 0, "The independent symmetry oracle resolves every structure in " + directory);
        return structures;
    }
    function modelStructures(data) {
        return sourceStructures(data.path).map(block => ({
            name: block.name,
            rows: block.rows.map(row => {
                // These two inputs declare z_Al1 = z_Ti1 in analysis/analysis.edi.
                if ((data.tag === "pd-xray-cwl_latp-bm01_scan" || data.tag === "pd-xray-cwl_latp_scan-4f") &&
                    block.name === "latp" && key(row) === "atom_site/Al1/fract_z") {
                    const leader = block.rows.find(item => key(item) === "atom_site/Ti1/fract_z");
                    return Object.assign({}, row, {independent: false, value: leader.value});
                }
                // The Ho2BaCuO5 input declares 54 displacement amplitudes owning its positions.
                if (data.tag === "pd-neut-tof_ho2bacuo5-wish" && block.name === "Ho2BaCuO5" && row.category === "atom_site")
                    return Object.assign({}, row, {independent: false});
                return row;
            })
        }));
    }
    function observed() {
        const structure = Session.project.currentStructure;
        const cell = structure.cell;
        const output = {};
        ["lengthA", "lengthB", "lengthC", "angleAlpha", "angleBeta", "angleGamma"].forEach(member => {
            const item = cell[member];
            verify(item !== null, " gate 3 tied cell fields remain present");
            output["cell//" + item.name] = item;
        });
        Probe.rows(structure.atomSites).forEach(row => {
            ["fractX", "fractY", "fractZ"].forEach(member => {
                const item = row[member];
                verify(item !== null, " gate 3 tied atom fields remain present");
                output["atom_site/" + row.label + "/" + item.name] = item;
            });
        });
        return output;
    }
    function test_reference_is_total_data() {
        const result = cases();
        verify(result.some(data => SymmetryOracle.structures(data.path).some(block =>
            block.rows.some(row => row.category === "atom_site" && !row.independent))), " gate 3 reference corpus requires dependent positional controls");
        return result;
    }
    function test_reference_is_total(data) {
        for (const block of sourceStructures(data.path)) {
            verify(block.rows.length >= 6, " gate 3 crysta supplies cell and positional freedom for " + block.name);
            verify(block.rows.some(row => row.independent), " gate 3 independent reference is nonvacuous for " + block.name);
        }
    }
    function test_app_freedom_and_implied_values_data() {
        return cases();
    }
    function test_app_freedom_and_implied_values(data) {
        open(data.path);
        const reference = modelStructures(data);
        const project = Session.project;
        const names = Probe.rows(project.structures).map(row => row.name);
        compare(names.slice().sort(), reference.map(block => block.name).sort(), "The app lists exactly the independently loaded structures");
        for (const block of reference) {
            project.currentStructureIndex = names.indexOf(block.name);
            compare(project.currentStructure.name, block.name, "The app shows the structure whose controls are checked");
            checkStructure(block.rows);
        }
    }
    function checkStructure(oracle) {
        verify(oracle.length >= 6, " gate 3 independent symmetry oracle supplies the cell");
        const items = observed();
        compare(Object.keys(items).length, oracle.length, " gate 3 app exposes every cell and coordinate field");
        oracle.forEach(row => {
            const item = items[key(row)];
            verify(item !== undefined, " gate 3 reference field exists in app");
            compare(item.refinable, row.independent, " gate 3 eligibility role equals crysta independent basis: " + key(row));
            verify(Math.abs(item.value - row.value) < 1e-10, " gate 3 tied field shows crysta-implied value: " + key(row));
        });
        const cellFields = fields.createObject(appWindow.contentItem, {
            structure: Session.project.currentStructure,
            width: appWindow.contentItem.width
        });
        const atomFields = sites.createObject(appWindow.contentItem, {
            structure: Session.project.currentStructure,
            width: appWindow.contentItem.width
        });
        widgets.push(cellFields, atomFields);
        verify(waitForPolish(appWindow, 2000), " gate 3 production field delegates settle");
        const reached = [];
        function checkField(field, row) {
            verify(field !== undefined && field.item && field.parameter, " gate 3 every independent-reference identity reaches a production control: " + key(row));
            compare(key({
                category: field.item.category,
                row: field.item.rowLabel,
                name: field.item.name
            }), key(row), " gate 3 rendered field belongs to its expected reference identity");
            verify(field.visible && field.width > 0 && field.height > 0, " gate 3 expected cell or coordinate control has visible geometry");
            compare(field.parameter.enabled, row.independent, " gate 3 dependent value control is disabled");
            const item = field.item;
            if (!row.independent)
                verify(!item.fittable && !field.parameter.fittable,
                    " gate 3 no symmetry-dependent value can be varied: " + key(row));
            else if (!item.fittable)
                verify(item.fitGroup === ParameterItem.NotMeasured || item.fitGroup === ParameterItem.ByConstraint,
                    " gate 3 a fit can only hold an independent value for a non-symmetry reason: " + key(row));
            compare(field.parameter.fittable, item.fittable || item.free, " gate 3 the vary control follows fit eligibility or lets the user clear an existing flag");
            verify(field.enabled, " gate 3 the field stays enabled so its value and explanation can be read");
            compare(field.readOnly, !row.independent, " gate 3 only independent values remain editable");
            const shown = String(field.parameter.value).trim().replace(/ ?[%°]$/, "");
            const fraction = /^(-?\d+)\/(\d+)$/.exec(shown);
            if (fraction) {
                verify(Math.abs(Number(fraction[1]) / Number(fraction[2]) - row.value) < 1e-10,
                    " gate 3 the displayed fraction is the exact crysta-implied value: " + key(row));
            } else {
                const value = NumberText.numberOf(shown);
                const mantissa = shown.split(/×10|[eE]/)[0].replace(/\([^)]*\)/, "");
                const decimals = (mantissa.split(".")[1] ?? "").length;
                const scale = value === 0 ? 1 : Math.abs(value / NumberText.numberOf(mantissa));
                const rounding = scale * 0.5 * Math.pow(10, -decimals);
                verify(shown !== "" && Math.abs(value - row.value) <= rounding + 1e-10,
                    " gate 3 the displayed number preserves the crysta-implied value to its written precision: " + key(row));
            }
            reached.push(key(row));
        }
        oracle.filter(row => row.category === "cell").forEach(row => {
            const field = Review.descendants(cellFields).find(field => field.item && field.item.name === row.name);
            checkField(field, row);
        });
        const table = Review.descendants(atomFields).find(item => item.objectName === "atomSites.list");
        verify(table !== undefined, " gate 3 production coordinate table must be instantiated");
        const labels = [...new Set(oracle.filter(row => row.category === "atom_site").map(row => row.row))];
        compare(table.count, labels.length, " gate 3 production coordinate table contains every reference site");
        labels.forEach((label, index) => {
            table.positionViewAtIndex(index, ListView.Center);
            tryVerify(() => table.itemAtIndex(index) !== null, 2000, " gate 3 production table materializes each required positional row");
            verify(waitForPolish(appWindow, 2000), " gate 3 positioned coordinate row settles");
            const delegate = table.itemAtIndex(index);
            oracle.filter(row => row.category === "atom_site" && row.row === label).forEach(row => {
                const field = Review.descendants(delegate).find(field => field.item && field.item.name === row.name);
                checkField(field, row);
            });
        });
        compare(reached.sort(), oracle.map(key).sort(), " gate 3 rendered cell and coordinate identities exactly equal the independent inventory");
        widgets.pop().destroy();
        widgets.pop().destroy();
    }
    function test_analysis_contains_exact_independent_set_data() {
        return cases();
    }
    function test_analysis_contains_exact_independent_set(data) {
        open(data.path);
        // The CeB₆ project declares its nuclear reference beside the magnetic phase and disables its link.
        // Structure controls are checked for both phases above. Analysis shows only the linked magnetic phase.
        const oracle = modelStructures(data).filter(block =>
            data.tag !== "pd-neut-cwl_ceb6-d20" || block.name !== "ceb6");
        const references = oracle.reduce((rows, block) =>
            rows.concat(block.rows.map(row => [structureKey(block.name, row), row])), []);
        const expectedByKey = new Map(references);
        const expected = references.map(([id]) => id).sort();
        const defaultRows = references.filter(([, row]) => row.independent).map(([id]) => id).sort();
        const previous = [Preferences.analysisShowBySymmetry, Preferences.analysisShowByConstraint,
            Preferences.analysisShowFixedSettings];
        try {
            Preferences.analysisShowBySymmetry = false;
            Preferences.analysisShowByConstraint = false;
            Preferences.analysisShowFixedSettings = false;
            const table = listing.createObject(appWindow.contentItem, {
                project: Session.project
            });
            widgets.push(table);
            verify(waitForPolish(appWindow, 2000), " gate 4 Analysis production table settles");
            const view = Review.descendants(table).find(item => item.objectName === "parameters.list");
            verify(view !== undefined, " gate 4 production Analysis table exists");

            function structureRows(model) {
                return Probe.rows(model).filter(row => row.blockKind === "structure" &&
                    (row.category === "cell" || (row.category === "atom_site" && row.name.startsWith("fract_"))));
            }
            function sourceKey(row) {
                return structureKey(row.blockName, {category: row.category, row: row.rowLabel, name: row.name});
            }

            const source = structureRows(Session.project.parameters);
            compare(source.map(sourceKey).sort(), expected,
                    " gate 4 ADR-0053 retains every independent and symmetry-dependent field in the source");
            for (const row of source) {
                const reference = expectedByKey.get(sourceKey(row));
                compare(row.refinable, reference.independent,
                        " gate 4 the independent oracle determines eligibility for " + sourceKey(row));
            }
            const rendered = view.sourceModel;
            compare(structureRows(rendered).map(sourceKey).sort(), defaultRows,
                    " gate 4 hiding symmetry-fixed values shows exactly the independent fields");
            Preferences.analysisShowBySymmetry = true;
            Preferences.analysisShowByConstraint = true;
            Preferences.analysisShowFixedSettings = true;
            verify(waitForPolish(appWindow, 2000), " gate 4 the same Analysis table applies the new preference");
            compare(structureRows(rendered).map(sourceKey).sort(), expected,
                    " gate 4 enabling symmetry-fixed, constrained and computed values shows exactly the full source inventory");
            for (const row of structureRows(rendered)) {
                if (!expectedByKey.get(sourceKey(row)).independent)
                    compare(row.fittable, false, " gate 4 a newly shown symmetry-dependent field cannot be fitted");
            }
        } finally {
            Preferences.analysisShowBySymmetry = previous[0];
            Preferences.analysisShowByConstraint = previous[1];
            Preferences.analysisShowFixedSettings = previous[2];
        }
    }
    function test_analysis_mode_follows_selector_data() {
        return [
            {
                tag: "joint",
                mode: "joint"
            },
            {
                tag: "sequential",
                mode: "sequential"
            },
            {
                tag: "independent",
                mode: "independent"
            }
        ];
    }
    function test_analysis_mode_follows_selector(data) {
        open("tests/fixtures/e04_t5/" + data.mode);
        const project = Session.project;
        compare(project.analysis.fittingMode, data.mode, " gate 5 fitting mode is loaded from the project file");
        tryVerify(() => project.readyForEdit(), 5000, "The initial dataset finishes loading before switching to Joint");
        project.analysis.fittingMode = "joint";
        compare(project.analysis.fittingMode, "joint", " gate 5 mode changes through project model");
        // Round-trip filtering invariant: the joint universe must be restored.
        // Experiment identities come from the independent fixture declaration.
        const names = ["hrpt", "second"];
        const declared = data.mode === "sequential" ? Array.from(project.bankLabels) :
            Probe.rows(project.experiments).map(row => row.name);
        compare(declared, names, " gate 5 model retains independently declared experiment or bank identities");
        tryVerify(() => names.every(name => Probe.rows(project.parameters).some(row =>
            row.blockKind === "experiment" && row.blockName === name)), 5000, " gate 5 joint table carries every experiment");
        const allRows = Probe.rows(project.parameters);
        const table = listing.createObject(appWindow.contentItem, {
            project: project
        });
        widgets.push(table);
        verify(waitForPolish(appWindow, 2000), " gate 5 production table settles");
        const view = Review.descendants(table).find(item => item.objectName === "parameters.list");
        verify(view !== undefined, " gate 5 rendered Analysis table exists");
        tryVerify(() => project.readyForEdit(), 5000, "The Joint view settles before restoring the declared fitting mode");
        project.analysis.fittingMode = data.mode;
        compare(project.analysis.fittingMode, data.mode, " gate 5 table uses project fitting mode");
        const keyOf = row => [row.blockKind, row.blockName, row.path].join("/");
        const visibleRows = rows => rows.filter(row => row.free || row.fitGroup === ParameterItem.NoGroup ||
            view.sourceModel.wanted[row.fitGroup - 1]);
        for (const index of [0, 1, 0]) {
            if (data.mode === "sequential")
                project.currentBank = index;
            project.currentExperimentIndex = index;
            tryVerify(() => project.currentExperimentIndex === index && project.readyForEdit() &&
                project.currentExperiment.name === names[index], 5000, "The selector finishes loading " + names[index]);
            compare(Probe.rows(project.parameters).map(keyOf).sort(), allRows.map(keyOf).sort(),
                " gate 5 source follows selector and retains shared structure in " + data.mode);
            tryVerify(() => JSON.stringify(Probe.rows(view.sourceModel).map(keyOf).sort()) ===
                JSON.stringify(visibleRows(allRows).map(keyOf).sort()), 2000,
                " gate 5 visible Analysis rows follow selector and the enabled show filters in " + data.mode);
        }
        if (data.mode === "independent") {
            project.analysis.fittingMode = "single";
            compare(project.analysis.fittingMode, "single", "Single fits the selected experiment alone");
            for (const index of [1, 0, 1]) {
                project.currentExperimentIndex = index;
                const expected = allRows.filter(row => row.blockKind === "structure" || row.blockName === names[index]);
                compare(Probe.rows(project.parameters).map(keyOf).sort(), expected.map(keyOf).sort(),
                    "Single's source contains exactly the selected experiment and shared structure");
                tryVerify(() => JSON.stringify(Probe.rows(view.sourceModel).map(keyOf).sort()) ===
                    JSON.stringify(visibleRows(expected).map(keyOf).sort()), 2000,
                    "Single's visible rows contain exactly the filtered selected experiment and shared structure");
            }
        }
        tryVerify(() => project.readyForEdit(), 5000, "The last selected dataset finishes loading before restoring Joint");
        project.analysis.fittingMode = "joint";
        compare(project.analysis.fittingMode, "joint", "The project accepts the restored Joint mode");
        tryVerify(() => JSON.stringify(Probe.rows(project.parameters).map(keyOf).sort()) === JSON.stringify(allRows.map(keyOf).sort()) &&
            JSON.stringify(Probe.rows(view.sourceModel).map(keyOf).sort()) === JSON.stringify(visibleRows(allRows).map(keyOf).sort()), 5000,
            " gate 5 switching back to Joint restores the exact source and visible row identities");
    }
    function test_count_consumers_follow_selection_data() {
        const result = [];
        ["joint", "sequential", "independent"].forEach(mode => {
            [0, 1].forEach(start => result.push({
                    tag: mode + "-from-" + start,
                    mode: mode,
                    start: start
                }));
        });
        return result;
    }
    function test_count_consumers_follow_selection(data) {
        appWindow.width = 1490;
        const directory = "tests/fixtures/e04_t5/" + data.mode;
        const input = JSON.parse(Probe.readFile("tests/fixtures/e04_t5/counts.json"));
        compare(SymmetryOracle.sourceHash(directory + "/structures/lbco.edi"), input.structure.sha256, " F3 count oracle names the exact structure input");
        const structures = sourceStructures(directory);
        compare(structures.map(block => block.name), ["lbco"], " F3 requires the independently named structure");
        const freedom = structures[0].rows;
        verify(freedom.length >= 6, " F3 independent crysta symmetry inventory is nonempty");
        const excluded = freedom.filter(row => !row.independent).map(key);
        const shared = input.structure.parameters;
        const names = ["hrpt", "second"];
        names.forEach(name => compare(SymmetryOracle.sourceHash(directory + "/experiments/" + name + ".edi"), input.experiments[name].sha256, " F3 count oracle names exact experiment input"));
        // The CW reader engages these three held values at zero for the authored TCH profile.
        // Fixed zero Z is not passed to crysta (adapter.cpp), so Analysis can list it
        // as not determined without the status bar counting it as a fit parameter.
        const defaults = [
            {category: "instrument", row: "", name: "calib_sample_displacement", free: false},
            {category: "instrument", row: "", name: "calib_sample_transparency", free: false},
            {category: "instrument_profile", row: "", name: "broad_lorentz_z", free: false, dormant: true}
        ];
        const initialKeys = rows => rows.map(row => Object.assign({}, row, {
            category: row.category === "peak" ? "instrument_profile" : row.category
        }));
        const setting = (category, row, name) => ({category, row, name, free: false, descriptor: true});
        function experimentRows(name) {
            const authored = initialKeys(input.experiments[name].parameters);
            return authored.concat(defaults, [setting("peak_profile", "", "cutoff_widths")],
                authored.filter(row => row.category === "background").map(row => setting("background", row.row, "position")),
                ["index_h", "index_k", "index_l"].map(item => setting("preferred_orientation", "lbco", item)));
        }
        // A series point fits both banks, and Joint fits both independent experiments. Single is the
        // selection-scoped mode for independent experiments without a linked series.
        const mode = data.mode === "independent" ? "single" : data.mode;
        function counts(index) {
            let rows = shared.concat(setting("scattering_length", "La", "length_fm")).map(row => Object.assign({block: "lbco"}, row));
            names.forEach((name, bank) => {
                if (mode !== "single" || index === bank)
                    rows = rows.concat(experimentRows(name).map(row => Object.assign({block: name}, row)));
            });
            const shown = rows.filter(row => !row.descriptor && !excluded.includes(key(row)));
            const free = shown.filter(row => row.free).length;
            return {
                total: rows.length,
                keys: rows.map(row => structureKey(row.block, row)).sort(),
                shown: shown.length,
                dormant: shown.filter(row => row.dormant).map(row => structureKey(row.block, row)).sort(),
                free: free,
                fixed: shown.filter(row => !row.free && !row.dormant).length
            };
        }
        const first = input.experiments.hrpt.parameters;
        const second = input.experiments.second.parameters;
        verify(first.length !== second.length, " F3 fixtures require unequal inventories");
        verify(first.filter(row => row.free).length !== second.filter(row => row.free).length, " F3 fixtures require unequal free counts");
        Ui.click(test, Probe, appWindow, "appBar.tab.home");
        Ui.click(test, Probe, appWindow, "home.start");
        open(directory);
        const project = Session.project;
        if (mode === "sequential")
            project.currentBank = data.start;
        project.currentExperimentIndex = data.start;
        tryVerify(() => project.currentExperimentIndex === data.start && project.readyForEdit(), 5000,
                  "The starting dataset finishes loading before its fitting mode is set");
        project.analysis.fittingMode = mode;
        compare(project.analysis.fittingMode, mode, "The project accepts the mode whose parameter counts are checked");
        // Initial setup may edit the mode. From here on only selection and page
        // navigation occur; no edit, save or recalculation can repair the cache.
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        tryVerify(() => Ui.control(Probe, appWindow, "parameters.list") !== null, 2000, " F3 count check reaches the Analysis page consumer");
        const view = Ui.control(Probe, appWindow, "parameters.list");
        Ui.click(test, Probe, appWindow, "appBar.tab.report");
        tryVerify(() => Ui.control(Probe, appWindow, "report.preview") !== null && project.report.complete, 15000,
            " F3 the real Report preview finishes drawing its template report");
        const report = Ui.control(Probe, appWindow, "report.preview");
        const reportFlags = model => model.parameters.map(row => [row.unique_name, row.free]).sort();
        const templateFlags = reportFlags(project.report.model);
        verify(templateFlags.length > 0, " F3 the report has a parameter inventory before any fit");
        const declaredFree = [shared, first, second].reduce((count, rows) =>
            count + rows.filter(row => row.free && !excluded.includes(key(row))).length, 0);
        compare(templateFlags.filter(([, free]) => free).length, declaredFree,
            " F3 the report's free count covers both authored experiments and the shared structure");
        compare(report.model.fitted, false, " F3 the declared input has no completed fit to report");
        const status = Ui.control(Probe, appWindow, "statusBar.parameters");
        verify(status !== null, " F3 status parameter count consumer exists");
        verify(waitForRendering(appWindow.contentItem), " F3 setup finishes rendering before selection-only checks");
        const calculationWatch = Probe.watch(project);
        const point = project.currentDatasetIndex;
        [data.start, 1 - data.start, data.start].forEach(index => {
            if (mode === "sequential") {
                // A point change loads and calculates measured data. Change only the bank of
                // the held point here to check that no calculation supplies the new counts.
                project.currentBank = index;
                compare(project.currentBank, index, "The selected bank changes without replacing the scan point");
                compare(project.currentDatasetIndex, point, "Switching banks keeps the held data point");
            } else {
                project.currentExperimentIndex = index;
                compare(project.currentExperimentIndex, index, "The requested experiment becomes selected");
            }
            tryVerify(() => project.readyForEdit() && project.currentExperiment.name === names[index], 5000,
                "The projection shows the selected experiment before reading its counts");
            const expected = counts(index);
            const reason = " F3 " + mode + " selector " + index;
            const actual = () => Probe.rows(view.sourceModel);
            tryCompare(project.parameters, "count", expected.total, 2000, reason + " source total is declared inventory");
            compare(Probe.rows(project.parameters).map(row => structureKey(row.blockName,
                {category: row.category, row: row.rowLabel, name: row.name})).sort(),
                expected.keys, reason + " source contains exactly the authored parameters, loaded defaults and descriptors");
            compare(project.parameters.freeCount, expected.free, reason + " source free count is declared free flags");
            compare(project.parameters.fixedCount, expected.fixed, reason + " source fixed count excludes slots the fit cannot use");
            compare(actual().filter(row => row.fitGroup === ParameterItem.NotMeasured)
                .map(row => structureKey(row.blockName, {category: row.category, row: row.rowLabel, name: row.name})).sort(),
                expected.dormant, reason + " the Analysis table identifies the dormant zero Z slots");
            tryVerify(() => actual().length === expected.shown, 2000, reason + " Analysis proxy total follows selection with symmetry-fixed rows hidden");
            compare(actual().filter(row => row.free).length, expected.free, reason + " Analysis proxy free count follows selection");
            const statusText = (expected.free + expected.fixed) + " in this fit (" + expected.free + " free, " + expected.fixed + " fixed)";
            tryCompare(status, "valueText", statusText, 2000, reason + " rendered status counts follow selection");
            tryVerify(() => project.report.complete && JSON.stringify(reportFlags(project.report.model)) === JSON.stringify(templateFlags) &&
                JSON.stringify(reportFlags(report.model)) === JSON.stringify(templateFlags), 15000,
                reason + " the model and the visible Report retain the template's exact parameters and flags through selection");
            compare(report.model.fitted, false, reason + " the unapplied selection does not invent a Fit result");
        });
        const events = Probe.events(calculationWatch);
        verify(!events.recalculated || events.recalculated.length === 0, " F3 selection counts refresh without an intervening recalculation");
    }
}
