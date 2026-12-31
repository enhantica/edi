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
    FontMetrics { id: fieldMetrics }
    property var widgets: []
    property var savedFilters
    property var expectedFilters

    function setShowFilters(notMeasured, symmetry, constraints, settings) {
        expectedFilters = {notMeasured, symmetry, settings};
        Preferences.analysisShowNotMeasured = notMeasured;
        Preferences.analysisShowBySymmetry = symmetry;
        Preferences.analysisShowByConstraint = constraints;
        Preferences.analysisShowFixedSettings = settings;
    }

    function init() {
        Session.closeProject();
        widgets = [];
        savedFilters = [Preferences.analysisShowNotMeasured, Preferences.analysisShowBySymmetry,
                        Preferences.analysisShowByConstraint, Preferences.analysisShowFixedSettings];
        setShowFilters(true, false, false, false);
        appWindow = application.createObject(null);
        verify(appWindow !== null, " gate 3 production app window exists");
    }
    function cleanup() {
        Probe.clearWatches();
        setShowFilters(...savedFilters);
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
        const savedUncertainty = ["pd-neut-cwl_cosio-d20_scan-162f", "pd-neut-cwl_cosio-d20_scan-324f"].includes(data.tag);
        const input = savedUncertainty ? Probe.readFile(data.path + "/structures/cosio.edi") : "";
        const coordinates = ["fract_x", "fract_y", "fract_z"];
        const atomRows = input.split("\n").map(line => line.trim().split(/\s+/));
        const precision = (row, field) => {
            const uncertainty = /\((0\.\d+)\)$/.exec(field);
            // IUCr 99 keeps two uncertainty digits and rounds the value to the same place.
            return uncertainty ? Object.assign({}, row, {
                decimals: 1 - Math.floor(Math.log10(Number(uncertainty[1]))),
                requireRoundedDisplay: row.category === "atom_site"
            }) : row;
        };
        return sourceStructures(data.path).map(block => ({
            name: block.name,
            rows: block.rows.map(row => {
                if (savedUncertainty && block.name === "cosio") {
                    if (row.category === "cell" && row.name === "length_a") {
                        const token = /^_cell\.length_a\s+(\S+?\(0\.\d+\))/m.exec(input);
                        verify(token !== null, "The fixture declares the full cell length and its decimal uncertainty");
                        return precision(row, token[1]);
                    }
                    if (row.category === "atom_site") {
                        const atom = atomRows.find(parts => parts[0] === row.row);
                        const coordinate = coordinates.indexOf(row.name);
                        verify(atom && coordinate >= 0 && atom.length > 2 + coordinate,
                               "The fixture declares each reference atom coordinate");
                        return precision(row, atom[2 + coordinate]);
                    }
                }
                if (data.tag === "pd-neut-cwl_yap-spodi_3k" && block.name === "Al2O3" &&
                    row.category === "cell" && row.name === "length_c") {
                    const input = Probe.readFile(data.path + "/structures/Al2O3.edi");
                    const token = /^_cell\.length_c\s+\d+\.(\d+)\(\)/m.exec(input);
                    verify(token !== null, "The authored cell length has no uncertainty and keeps its given digits");
                    return Object.assign({}, row, {decimals: token[1].length});
                }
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
        const cells = oracle.filter(row => row.category === "cell");
        const cellField = row => Review.descendants(cellFields).find(field => field.item && field.item.name === row.name);
        const laidOut = field => field && field.visible && field.width > 0 && field.height > 0;
        tryVerify(() => !isPolishScheduled(cellFields) && cells.every(row => laidOut(cellField(row))), 5000,
                  "The cell controls with the expected identities finish their own layout");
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
            verify(Math.abs(item.value - row.value) < 1e-10,
                   "The displayed field owns the full independently implied value: " + key(row));
            const shown = field.text.trim().replace(/ ?[%°]$/, "");
            const fraction = /^(-?\d+)\/(\d+)$/.exec(shown);
            if (fraction && !row.requireRoundedDisplay) {
                verify(Math.abs(Number(fraction[1]) / Number(fraction[2]) - row.value) < 1e-10,
                    " gate 3 the displayed fraction is the exact crysta-implied value: " + key(row));
            } else {
                const value = Ui.numericText(shown);
                const exact = Math.abs(value - row.value) < 1e-10;
                const room = field.width - field.leftPadding - field.rightPadding;
                fieldMetrics.font = field.font;
                // ADR-0017 §21: one digit is allowed only if both complete two-digit forms are too wide.
                const two = Number(row.value.toPrecision(2));
                const one = Number(row.value.toPrecision(1));
                const tokenWidth = (rounded, digits) => Math.min(fieldMetrics.advanceWidth(String(rounded)),
                    fieldMetrics.advanceWidth(Ui.scientificText(row.value.toExponential(digits - 1))));
                const twoFits = tokenWidth(two, 2) <= room + 0.01;
                const oneFits = tokenWidth(one, 1) <= room + 0.01;
                let expected = !twoFits && oneFits ? one : two;
                const most = row.decimals === undefined ? 6 :
                    row.decimals + 1 + Math.floor(Math.log10(Math.abs(row.value)));
                for (let digits = most; digits >= 2; --digits) {
                    const rounded = Number(row.value.toPrecision(digits));
                    const decimal = String(rounded);
                    const scientific = Ui.scientificText(rounded.toExponential());
                    const token = scientific.length < decimal.length ? scientific : decimal;
                    if (fieldMetrics.advanceWidth(token) <= room + 0.01) {
                        expected = rounded;
                        break;
                    }
                }
                verify((!row.requireRoundedDisplay && exact) || Math.abs(value - expected) < 1e-10,
                       "The field shows the implied number at a permitted precision: " + key(row) +
                       " shows " + shown + ", expected " + expected + (row.requireRoundedDisplay ? "" : " or " + row.value));
            }
            reached.push(key(row));
        }
        cells.forEach(row => checkField(cellField(row), row));
        const table = Review.descendants(atomFields).find(item => item.objectName === "atomSites.list");
        verify(table !== undefined, " gate 3 production coordinate table must be instantiated");
        const labels = [...new Set(oracle.filter(row => row.category === "atom_site").map(row => row.row))];
        tryCompare(table, "count", labels.length, 5000, "The production coordinate table lays out all reference sites");
        labels.forEach((label, index) => {
            table.positionViewAtIndex(index, ListView.Center);
            const coordinates = oracle.filter(row => row.category === "atom_site" && row.row === label);
            const fieldOf = (delegate, row) => Review.descendants(delegate).find(field => field.item && field.item.name === row.name);
            tryVerify(() => {
                const delegate = table.itemAtIndex(index);
                return delegate && !isPolishScheduled(delegate) && coordinates.every(row => laidOut(fieldOf(delegate, row)));
            }, 5000, "The positioned coordinate controls finish their own layout for " + label);
            const delegate = table.itemAtIndex(index);
            coordinates.forEach(row => checkField(fieldOf(delegate, row), row));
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
    function visibleFixtureRows(rows) {
        return rows.filter(row => row.free ||
            (!row.symmetry && !row.descriptor) ||
            (row.symmetry && expectedFilters.symmetry) ||
            (row.descriptor && expectedFilters.settings))
            .filter(row => !row.dormant || expectedFilters.notMeasured);
    }
    function fixtureKeys(rows) {
        return rows.map(row => structureKey(row.block, row)).sort();
    }
    function observedKey(row) {
        return structureKey(row.blockName, {category: row.category, row: row.rowLabel, name: row.name});
    }
    function expectedScope(rows, mode, name) {
        return mode === "single" ? rows.filter(row => row.block === "lbco" || row.block === name) : rows;
    }
    function checkAnalysisRows(project, view, rows, mode, selected) {
        // The Analysis table scope for ordinary Independent mode is not decided.
        if (mode === "independent")
            return;
        const expected = expectedScope(rows, mode, selected);
        const source = Probe.rows(project.parameters);
        compare(source.map(observedKey).sort(), fixtureKeys(expected),
                "The Analysis source has the independently declared identities in " + mode);
        const shown = visibleFixtureRows(expected);
        tryVerify(() => JSON.stringify(Probe.rows(view.sourceModel).map(observedKey).sort()) ===
            JSON.stringify(fixtureKeys(shown)), 2000,
            "The rendered Analysis table applies the selected show filters in " + mode);
        const actual = Probe.rows(view.sourceModel);
        compare(actual.filter(row => row.free).map(observedKey).sort(), fixtureKeys(shown.filter(row => row.free)),
                "The displayed Analysis Free count and flags match the declared rows in " + mode);
        compare(actual.filter(row => row.fitGroup === ParameterItem.NotMeasured).map(observedKey).sort(),
                fixtureKeys(shown.filter(row => row.dormant)),
                "The visible Analysis table classifies exactly the dormant zero Z rows as not measured in " + mode);
    }
    function test_analysis_mode_follows_selector(data) {
        const directory = "tests/fixtures/e04_t5_report_modes/" + data.mode;
        const rows = fixtureInventory(directory);
        open(directory);
        const project = Session.project;
        const names = ["hrpt", "second"];
        compare(project.analysis.fittingMode, data.mode, "The project opens in its authored fitting mode");
        const declared = data.mode === "sequential" ? Array.from(project.bankLabels) :
            Probe.rows(project.experiments).map(row => row.name);
        compare(declared, names, "The fixture's experiments or series banks are available in authored order");
        const table = listing.createObject(appWindow.contentItem, {project});
        widgets.push(table);
        verify(waitForPolish(appWindow, 2000), "The production Analysis table settles");
        const view = Review.descendants(table).find(item => item.objectName === "parameters.list");
        verify(view !== undefined, "The production Analysis table can be observed");

        const modes = data.mode === "independent" ? ["joint", "independent", "single", "joint"] :
            ["joint", data.mode, "joint"];
        for (const mode of modes) {
            tryVerify(() => project.readyForEdit(), 5000, "The data are ready before switching " + mode);
            project.analysis.fittingMode = mode;
            compare(project.analysis.fittingMode, mode, "The Analysis mode accepts the requested " + mode);
            for (const index of [0, 1, 0]) {
                if (data.mode === "sequential")
                    project.currentBank = index;
                project.currentExperimentIndex = index;
                tryVerify(() => project.currentExperimentIndex === index && project.readyForEdit() &&
                    project.currentExperiment.name === names[index], 5000, "The selector finishes loading " + names[index]);
                checkAnalysisRows(project, view, rows, mode, names[index]);
            }
        }
        setShowFilters(false, true, true, true);
        checkAnalysisRows(project, view, rows, "joint", names[0]);
    }

    function test_count_consumers_follow_selection_data() {
        const result = [];
        ["joint", "sequential", "independent", "single"].forEach(mode => {
            [0, 1].forEach(start => result.push({
                    tag: mode + "-from-" + start,
                    mode: mode,
                    start: start
                }));
        });
        return result;
    }
    function fixtureInventory(directory) {
        const input = JSON.parse(Probe.readFile("tests/fixtures/e04_t5_report_modes/counts.json"));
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
        const rows = shared.concat(setting("scattering_length", "La", "length_fm"))
            .map(row => Object.assign({block: "lbco", symmetry: excluded.includes(key(row))}, row));
        for (const name of names)
            rows.push(...experimentRows(name).map(row => Object.assign({block: name}, row)));
        const first = input.experiments.hrpt.parameters;
        const second = input.experiments.second.parameters;
        verify(first.length !== second.length, "The fixture's experiment inventories differ");
        verify(first.filter(row => row.free).length !== second.filter(row => row.free).length,
               "The fixture's experiment free counts differ");
        return rows;
    }

    function renderedReportRows(report, section, index, record, category, expected, parse) {
        const prefix = "report." + section + "." + index + ".";
        let slot;
        let table;
        tryVerify(() => {
            slot = Review.descendants(report.contentItem).find(item =>
                item.objectName.startsWith(prefix) && item.name === category);
            if (!slot)
                return false;
            Ui.scrollIntoView(slot);
            table = slot.item && Review.descendants(slot.item).find(item =>
                item.visible && item.headerItem && typeof item.itemAtIndex === "function");
            return table !== undefined && table !== null && Ui.rendered(table.headerItem);
        }, 5000, "The Report renders the " + category + " table for " + record);
        compare(slot.parent.modelData.id, record, "The parameter table belongs to its authored Report record");
        compare(table.count, expected.length, "The rendered " + category + " table has the authored row count for " + record);
        const names = [];
        for (let row = 0; row < expected.length; ++row) {
            let labels;
            tryVerify(() => {
                const delegate = table.itemAtIndex(row);
                if (!delegate)
                    return false;
                const cell = Review.descendants(delegate).find(item => item.column === 0 && typeof item.text === "string");
                if (!cell)
                    return false;
                Ui.scrollIntoView(cell);
                labels = Review.textItems(cell).filter(Ui.rendered);
                return labels.length > 0;
            }, 2000, "The Report paints column one of " + category + " row " + (row + 1) + " for " + record);
            names.push(parse(labels.map(item => item.text).join("")));
        }
        compare(names, expected, "The rendered " + category + " rows use the authored identifiers for " + record);
    }

    function test_count_consumers_follow_selection(data) {
        appWindow.width = 1490;
        const mode = data.mode;
        const directory = "tests/fixtures/e04_t5_report_modes/" + (mode === "single" ? "independent" : mode);
        const rows = fixtureInventory(directory);
        const names = ["hrpt", "second"];
        // This is the Report of the whole authored project, or both banks of the template point
        // for a series (ADR-0036 §3). Switching the live selection alone never changes that scope.
        const reportRows = rows.filter(row => !row.symmetry && !row.descriptor);
        const expectedReport = reportRows.map(row => [structureKey(row.block, row), row.free]).sort();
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
        const reportFlags = model => model.parameters.map(row => [structureKey(row.datablock,
            {category: row.category, row: row.entry ?? "", name: row.name}), row.free]).sort();
        function checkReport() {
            tryVerify(() => project.report.complete, 15000, "The full authored Report scope finishes publishing");
            const model = project.report.model;
            compare(model.parameters.length, reportRows.length, "The Report contains every independently declared parameter in its scope");
            compare(reportFlags(model), expectedReport, "The Report has the authored parameter identities and individual Free flags");
            compare(model.fitted, false, "The unapplied selection does not invent a Fit result");
            let heading;
            tryVerify(() => {
                heading = Review.descendants(report.contentItem).find(item =>
                    item.visible && typeof item.text === "string" && /^\d+\.\s+Analysis$/.test(item.text));
                if (heading)
                    Ui.scrollIntoView(heading);
                return heading && Ui.rendered(heading);
            }, 2000, "The real preview renders the Report Analysis section in its viewport");
        }
        checkReport();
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
            checkAnalysisRows(project, view, rows, mode, names[index]);
            if (mode !== "independent") {
                const scoped = expectedScope(rows, mode, names[index]);
                const fittable = scoped.filter(row => !row.descriptor && !row.symmetry && !row.dormant);
                const free = fittable.filter(row => row.free).length;
                const fixed = fittable.length - free;
                compare(project.parameters.freeCount, free, "The Analysis free count is declared by authored flags");
                compare(project.parameters.fixedCount, fixed, "The Analysis fixed count excludes ineligible slots");
                tryCompare(status, "valueText", fittable.length + " in this fit (" + free + " free, " + fixed + " fixed)",
                           2000, "The visible status count follows the independently scoped parameters");
            }
            checkReport();
        });
        const sites = [...new Set(rows.filter(row => row.category === "atom_site").map(row => row.row))];
        renderedReportRows(report, "structures", 0, "lbco", "atom_site", sites, text => text);
        for (const [index, name] of names.entries()) {
            const input = Probe.readFile(directory + "/experiments/" + name + ".edi");
            const blocks = /^_background\.intensity\r?\n([^\r\n]+(?:\r?\n[^\r\n]+)*)/m.exec(input);
            verify(blocks !== null, "The fixture declares named background points for " + name);
            const positions = blocks[1].trim().split(/\r?\n/).map(line => line.trim().split(/\s+/));
            compare(positions.map(parts => parts[0]), rows.filter(row => row.block === name && row.category === "background" &&
                !row.descriptor).map(row => row.row), "The authored background rows match the fixture inventory for " + name);
            renderedReportRows(report, "experiments", index, name, "background",
                positions.map(parts => Number(parts[1])), Ui.numericText);
        }
        const events = Probe.events(calculationWatch);
        verify(!events.recalculated || events.recalculated.length === 0, " F3 selection counts refresh without an intervening recalculation");
    }
}
