// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "PowderCalculation"
    when: windowShown
    property var app

    Component {
        id: application
        Main {}
    }
    FontMetrics { id: selectorInk }

    function initTestCase() {
        RunLog.dismissCrash();
        AppState.reset();
        app = application.createObject(null, {
            width: 1400,
            height: 1000,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "The Calculation tests use the rendered production application");
    }

    function cleanup() {
        Session.closeProject();
        Probe.releaseScratchProjects();
        app.width = 1400;
    }

    function cleanupTestCase() {
        if (app)
            app.destroy();
    }

    function page(name) {
        Ui.click(test, Probe, app, "appBar.tab." + name);
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        return Ui.page(app);
    }

    function openProject(path, methods = {}) {
        const copy = SettingsProof.copyProject(Probe.repoUrl(path));
        for (const phase of Object.keys(methods)) {
            const file = "structures/" + phase + ".edi";
            const structure = SettingsProof.text(copy, file);
            verify(structure.includes("data_" + phase), "The authored method is set on the intended structure block");
            const tag = phase === "beta" ? "_edi_structure.calc_method" : "_structure.calc_method";
            verify(SettingsProof.write(copy, file, structure + "\n" + tag + " " + methods[phase] + "\n"), "The disposable input declares each requested method through its structure item");
        }
        if (Object.values(methods).includes("pawley"))
            seedPawleyRows(copy);
        verify(Session.openProject(copy), "The real app opens the hand-authored powder project: " + Session.lastError);
        tryVerify(() => app.pagesWanted > 0 && app.pagesWanted === app.pagesBuilt, 10000, "The app instantiates the production workflow pages");
        tryCompare(Session.project, "calculating", false, 10000, "The loaded powder fixture finishes calculating before pointer input");
        return copy;
    }

    function seedPawleyRows(copy) {
        const fields = ["structure_id", "index_h", "index_k", "index_l", "f_squared"];
        for (const bank of ["first", "second"]) {
            const file = "experiments/" + bank + ".edi";
            const source = SettingsProof.text(copy, file);
            const category = bank === "first" ? "_extracted_intensity." : "_edi_extracted_intensity.";
            const loop = fields.map(field => category + field).join("\n");
            verify(SettingsProof.write(copy, file, source + "\nloop_\n" + loop + "\nalpha 1 0 0 7.5\nbeta 1 0 0 4.25\n"), "Each bank starts with one unmarked hkl for each Pawley structure");
        }
    }

    function press(item) {
        verify(item !== null && item !== undefined && item.enabled, "The actual visible acceptance control is available for pointer input");
        const target = Ui.target(item);
        Ui.scrollIntoView(target);
        let at = null;
        tryVerify(() => {
            at = Ui.clickPoint(target);
            for (let parent = target; parent; parent = parent.parent)
                if (parent.moving === true || isPolishScheduled(parent)) return false;
            return at !== null;
        }, 5000, "The scrolled control and its containing layouts settle at an exposed pointer target");
        let delay = 0;
        for (let parent = item.parent; parent; parent = parent.parent) {
            if (typeof parent.pressDelay === "number")
                delay = Math.max(delay, parent.pressDelay + 1);
        }
        mouseClick(target, at.x, at.y, Qt.LeftButton, Qt.NoModifier, delay);
    }

    function rowAt(table, index) {
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        tryVerify(() => table.itemAtIndex(index) !== null, 2000, "The actual table renders the requested data row");
        return table.itemAtIndex(index);
    }

    function calculation(index) {
        const table = findChild(Ui.page(app), "structures.list");
        verify(table !== null, "The Structure page uses its real Structures table");
        const row = rowAt(table, index);
        const matches = Render.descendants(row).filter(item => item.visible && typeof item.textAt === "function" && item.count === 3 && item.textAt(0) === "Rietveld" && item.textAt(1) === "Le Bail" && item.textAt(2) === "Pawley");
        compare(matches.length, 1, "Each Structure row offers one Calculation selector with the three specified methods");
        return matches[0];
    }

    function choose(index, method) {
        const selector = calculation(index);
        const option = ["Rietveld", "Le Bail", "Pawley"].indexOf(method);
        press(selector);
        tryCompare(selector.popup, "opened", true, 2000, "The Calculation options open on pointer input");
        press(rowAt(selector.popup.contentItem, option));
        tryCompare(selector, "currentText", method, 2000, "The clicked method becomes the selected Calculation");
        tryCompare(Session.project, "calculating", false, 10000, "The real method edit completes its update");
    }

    function atomGroups() {
        const visible = Render.descendants(Ui.page(app)).filter(item => item.visible && item.shown !== false);
        return ["atom_site", "atom_site_aniso", "atom_site_moment"].filter(id => visible.some(item => item.objectName === "group." + id));
    }

    function checkSelectorWidth(selector, options) {
        verify(selector && selector.indicator, "The rendered selector reserves room for its arrow");
        compare(Array.from({length: selector.count}, (_, i) => selector.textAt(i)), options,
                "The rendered selector offers all independently specified options");
        const label = Render.texts(selector.contentItem).find(item => item.text === selector.currentText);
        verify(label, "The closed selector paints the selected option as text");
        selectorInk.font = label.font;
        const needed = Math.max(...options.map(option => selectorInk.advanceWidth(option)));
        const left = label.mapToItem(selector, 0, 0).x + (label.leftPadding || 0);
        const arrow = selector.indicator.mapToItem(selector, 0, 0).x;
        const available = Math.min(label.width - (label.leftPadding || 0) - (label.rightPadding || 0), arrow - left);
        verify(available + 1 >= needed && !label.truncated,
               "The selector paints its longest option without truncation or overlap with the arrow");
    }

    function test_calculation_column_and_magnetic_atom_content() {
        const location = openProject("tests/fixtures/magnetic_stall/frame");
        const structureFile = "structures/cosio.edi";
        const structurePage = page("structure");
        const groups = ["atom_site", "atom_site_aniso", "atom_site_moment"];
        compare(atomGroups(), groups, "Magnetic Rietveld shows atoms, ADPs and moments");
        const table = findChild(structurePage, "structures.list");
        verify(table && table.headerItem, "The Structures table and header are rendered");
        const headers = Render.descendants(table.headerItem).filter(item => item.visible);
        const header = name => headers.find(item => item.text === name);
        const typeHeading = header("Type");
        const structureHeading = header("Structure");
        const calculationHeading = header("Calculation");
        verify(typeHeading && structureHeading && calculationHeading, "The Structures table visibly labels Type, Structure and Calculation");
        const x = item => item.mapToItem(table.headerItem, 0, 0).x;
        verify(x(typeHeading) < x(structureHeading) && x(structureHeading) < x(calculationHeading), "Calculation follows Structure and Type in the rendered column order");
        compare(calculation(0).currentText, "Rietveld", "A saved structure with no method defaults to Rietveld");
        verify(Session.save(), "The original Rietveld project saves through the app");
        const before = SettingsProof.text(location, structureFile);
        verify(before.includes("_atom_site.id") && before.includes("_atom_site_moment."), "The saved byte control contains the authored atoms and moments");
        for (const method of ["Le Bail", "Pawley"]) {
            choose(0, method);
            tryVerify(() => atomGroups().length === 0, 2000, "Profile matching hides the atom-site, ADP and moment groups");
            verify(Session.save(), "The selected profile-matching method saves through the app");
            const token = method.toLowerCase().replace(" ", "_");
            const saved = SettingsProof.text(location, structureFile);
            verify(new RegExp("^_structure\\.calc_method\\s+" + token + "\\s*$", "m").test(saved), "The chosen method is saved under the canonical native structure item");
            choose(0, "Rietveld");
            tryVerify(() => JSON.stringify(atomGroups()) === JSON.stringify(groups), 2000, "Switching back returns the three rendered atom groups");
            verify(Session.save(), "The restored Rietveld method saves through the app");
            compare(SettingsProof.text(location, structureFile), before, "Switching back preserves the saved Rietveld structure, including every atom, ADP and moment");
        }
    }

    function test_structure_and_calculation_columns_fit_widest_options() {
        app.width = 800;
        openProject("tests/fixtures/magnetic_stall/frame");
        const table = findChild(page("structure"), "structures.list");
        verify(table && waitForPolish(table), "The narrow Structures table completes layout before measuring the selectors");
        const kind = findChild(rowAt(table, 0), "structures.kind.0");
        compare(kind?.currentText, "Magnetic", "The widest Structure option is selected and rendered");
        checkSelectorWidth(kind, ["Crystal", "Magnetic"]);
        checkSelectorWidth(calculation(0), ["Rietveld", "Le Bail", "Pawley"]);
    }

    function linkedTable() {
        const experimentPage = page("experiment");
        Ui.expandGroup(test, Probe, app, "group.linked_structure");
        const table = findChild(experimentPage, "linkedStructure.list");
        verify(table && table.count === 2, "The experiment displays both independently linked phases");
        return table;
    }

    function test_rietveld_powder_project_keeps_editable_scales() {
        openProject("tests/fixtures/powder_calculation/two_banks");
        const table = linkedTable();
        for (let index = 0; index < table.count; ++index) {
            const scale = findChild(rowAt(table, index), "linkedStructure.scale." + index);
            verify(scale && scale.visible && scale.enabled && scale.item.fittable, "A phase in the ordinary Rietveld project retains its editable scale");
        }
    }

    function test_experiment_scale_and_weight_fraction() {
        openProject("tests/fixtures/powder_calculation/two_banks", {
            "alpha": "le_bail"
        });
        const table = linkedTable();
        const scale = findChild(rowAt(table, 0), "linkedStructure.scale.0");
        const control = findChild(rowAt(table, 1), "linkedStructure.scale.1");
        verify(scale && scale.visible && scale.enabled, "The Le Bail phase still displays its held scale value");
        verify(!scale.item.fittable, "The Le Bail scale is ineligible for fitting");
        verify(/Le Bail|profile match|intensit/i.test(String(scale.item.fitReason)), "The disabled Free control names intensity extraction in its reason");
        const popup = Ui.parameterPopup(test, scale, Qt.LeftButton);
        const toggle = Ui.parameterPopupItem(test, scale, popup, "free");
        verify(toggle && !toggle.enabled, "The real Le Bail scale Free checkbox is disabled");
        keyClick(Qt.Key_Escape);
        tryCompare(popup, "opened", false, 2000, "The linked scale editor closes before comparing rows");
        verify(control && control.visible && control.enabled && control.item.fittable, "The other phase in the same experiment keeps its normal Rietveld scale");
        for (let index = 0; index < table.count; ++index) {
            const fraction = findChild(rowAt(table, index), "linkedStructure.weightFraction." + index);
            compare(fraction.shownValue, "—", "The experiment with a Le Bail link has no displayed weight fractions");
        }
        const rows = analysisRows(analysisTable());
        for (const category of ["atom_site.", "linked_structure.scale"]) {
            const names = rows.filter(row => String(row.uid).startsWith(category)).map(row => row.fullName);
            verify(names.some(name => /\bbeta\b/.test(name)), "The Rietveld neighbour keeps its Analysis parameters in " + category);
            verify(!names.some(name => /\balpha\b/.test(name)), "The Le Bail phase adds no Analysis parameters in " + category);
        }
    }

    function analysisTable() {
        const analysis = page("analysis");
        const table = findChild(analysis, "parameters.list");
        verify(table, "Analysis displays the actual Parameters table");
        return table;
    }

    function analysisRows(table) {
        return Probe.rows(table.sourceModel).map(row => row.parameter);
    }

    function selectorOptions(root, suffix) {
        const selector = findChild(root, "parameters." + suffix);
        verify(selector && selector.count > 0, "Analysis shows the populated " + suffix + " selector");
        return Array.from({length: selector.count}, (_, index) => selector.textAt(index));
    }

    function methodIdle(parameter) {
        const uid = String(parameter.uid);
        return /^(?:atom_site(?:_aniso|_moment)?|magnetic_form_factor|absorption)\./.test(uid) || uid === "linked_structure.scale";
    }

    function test_analysis_hides_unused_rows_and_restores_their_flags() {
        openProject("tests/fixtures/magnetic_stall/frame");
        const describe = rows => rows.map(row => JSON.stringify([row.fullName, row.free])).sort();
        let table = analysisTable();
        const initial = analysisRows(table);
        const idle = initial.filter(methodIdle);
        for (const name of ["atom_site.", "atom_site_moment.", "linked_structure.scale"])
            verify(idle.some(row => String(row.uid).startsWith(name)), "Rietveld loads the original category witness " + name);
        verify(idle.some(row => /\.adp_iso$/.test(String(row.uid)) && row.free), "The saved displacement witness has a free flag to preserve");
        verify(idle.some(row => row.free) && idle.some(row => !row.free), "Rietveld starts with both set and clear flags on the unused fields");
        const admitted = describe(initial.filter(row => !methodIdle(row)));
        const before = describe(initial);
        const selectors = () => ["datablock", "category", "variability"].map(name => selectorOptions(Ui.page(app), name));
        const beforeOptions = selectors();
        const rootCounts = options => options.map(values => Number(values[0].match(/\((\d+)\)$/)?.[1]));
        compare(rootCounts(beforeOptions), [initial.length, initial.length, initial.length], "Every unfiltered Rietveld selector counts the whole table");
        for (const method of ["Le Bail", "Pawley"]) {
            page("structure");
            choose(0, method);
            table = analysisTable();
            const contents = describe(analysisRows(table));
            const missing = admitted.filter(row => !contents.includes(row));
            const extra = contents.filter(row => !admitted.includes(row));
            tryCompare(table, "count", admitted.length, 2000,
                       "Extraction removes unused fields from the actual table. Missing " + missing.join(", ") + "; extra " + extra.join(", "));
            compare(describe(analysisRows(table)), admitted, "The extraction table retains every other parameter and excludes each unused identity");
            const options = selectors();
            compare(rootCounts(options), [admitted.length, admitted.length, admitted.length], "All three selector totals exclude every unused field");
            verify(!options[1].some(label => /Atomic (?:coordinates|occupancies|displacement)|Magnetic moments|Linked structures|Atom sites/.test(label)),
                   "No selector category counts hidden atomic, displacement, magnetic or scale parameters");
            page("structure");
            choose(0, "Rietveld");
            table = analysisTable();
            tryCompare(table, "count", before.length, 2000, "Returning to Rietveld restores all parameter rows");
            compare(describe(analysisRows(table)), before, "The restored Analysis identities retain their original free flags");
            compare(selectors(), beforeOptions, "Every datablock, category and parameter selector restores its Rietveld counts");
        }
    }

    function test_pawley_intensities_count_without_an_analysis_row() {
        openProject("tests/fixtures/powder_calculation/two_banks", {
            "alpha": "pawley",
            "beta": "pawley"
        });
        const table = analysisTable();
        const rows = analysisRows(table);
        verify(rows.length > 0 && rows.every(row => !/extracted_intensit|pawley intensit/i.test([row.fullName, row.uid, row.rowLabel].join(" "))),
               "Every Analysis row represents an ordinary parameter with no Pawley intensity row");
        verify(!selectorOptions(Ui.page(app), "category").some(text => /Pawley intensities/.test(text)),
               "The category selector has no grouped intensity entry");
        table.sourceModel.nameFilter = "extracted_intensities[";
        tryCompare(table, "count", 0, 2000, "The actual rendered table cannot find a Pawley intensity row by its former identity");
        const status = Ui.control(Probe, app, "statusBar.parameters");
        verify(status, "The actual status bar displays the independent fit totals");
        const ordinaryFree = rows.filter(row => row.fittable && row.free).length;
        const ordinaryFixed = rows.filter(row => row.fittable && !row.free).length;
        const intensities = 4;
        tryCompare(status, "valueText", `${ordinaryFree + ordinaryFixed + intensities} in this fit (${ordinaryFree + intensities} free, ${ordinaryFixed} fixed)`,
                   2000, "One orbit for each of two structures and two banks counts as four free intensities despite the saved unmarked inputs");
    }

    function test_magnetic_drift_has_the_best_state_status() {
        const copy = openProject("docs/user/cli/pd-neut-cwl_cosio-d20_2k/project", {cosio: "le_bail"});
        const file = "experiments/d20.edi";
        const source = SettingsProof.text(copy, file);
        verify(source.includes("_instrument_profile.asym_fcj_sl 0()"), "The owner drift witness starts with the published FCJ input");
        verify(SettingsProof.write(copy, file, source.replace("_instrument_profile.asym_fcj_sl 0()", "_instrument_profile.asym_fcj_sl 0")),
               "The owner free set holds both FCJ apertures fixed");
        const analysis = "analysis/analysis.edi";
        verify(SettingsProof.write(copy, analysis, SettingsProof.text(copy, analysis) + "\n_minimizer.max_iterations 1000\n"),
               "The measured owner input retains the generous limit so it cannot manufacture an early stop");
        Session.closeProject();
        verify(Session.openProject(copy), "The app opens the disposable owner drift project");
        tryCompare(Session.project, "calculating", false, 10000, "The owner free set has reached the actual current pattern");
        page("analysis");
        Ui.click(test, Probe, app, "statusBar.fit.button");
        tryVerify(() => !Session.project.fit.running && Number(Session.project.fit.iterations) > 0,
                  15000, "The actual fit reaches its terminal state before reading the status");
        verify(Number(Session.project.fit.iterations) <= 50, "The magnetic fit stops within the owner's iteration bound");
        const outcome = Ui.control(Probe, app, "statusBar.fit.outcome");
        verify(outcome, "The fit outcome is visible in the actual status bar");
        verify(Session.save(), "The delivered fit saves its recorded stopping rule");
        const savedRule = SettingsProof.text(copy, analysis).match(/^_fit_result\.stopping_rule\s+(\S+)/m)?.[1];
        tryCompare(outcome, "valueText", "Best state kept", 2000,
                   "The application names the lower state it retained (saved stopping rule " + savedRule + ")");
    }
}
