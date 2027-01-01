import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import OnboardingAcceptance 1.0
import PatternPolishAcceptance 1.0
import ReportAcceptance 1.0
import ProjectTextAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "E04Review.js" as Review
import "AtomsSelector.js" as Atoms
import "NumericCellInk.js" as Ink

TestCase {
    id: test
    name: "MagneticPreview"
    when: windowShown
    property var appWindow
    property var scratch
    property var repeatFitPreferences: null
    property var priorChartPalette: null
    property string priorMessageLevel
    ProjectTextProof { id: dictionaryProof }
    Component { id: application; Main {} }
    Component { id: preferences; AppPreferencesDialog {} }
    Component { id: fitPublication; SignalSpy { signalName: "finished" } }
    Component { id: analysisParameters; ParametersGroup { width: 760; y: 60; z: 1000; tableViewportHeight: 500 } }
    Component { id: pattern; PatternChart { width: 1200; height: 800 } }
    Component { id: lightFigure; FigureColors { light: true } }
    function init() {
        priorMessageLevel = Preferences.loggingLevel;
        scratch = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/magnetic_pnma/app-project"));
        verify(Session.openProject(scratch), "The magnetic preview opens the independent cobalt input");
        appWindow = Ui.createTestWindow(application, 1400, 1000);
        verify(appWindow !== null, "Magnetic display checks use the production application window");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 10000, "The magnetic project builds its real pages");
        tryCompare(Session.project, "calculating", false, 15000, "The initial magnetic calculation finishes");
    }
    function cleanup() {
        Preferences.loggingLevel = priorMessageLevel;
        Session.closeProject();
        if (repeatFitPreferences !== null) {
            Preferences.engineThreads = repeatFitPreferences.threads;
            Preferences.showFitResults = repeatFitPreferences.showResults;
            repeatFitPreferences = null;
        }
        if (priorChartPalette !== null) {
            Preferences.colourScheme = priorChartPalette;
            priorChartPalette = null;
        }
        appWindow.destroy();
    }
    function click(name) { Ui.click(test, Probe, appWindow, name); }
    function groups(page, tier) {
        click("appBar.tab." + page);
        click("sideBar.tab." + tier);
        verify(waitForPolish(appWindow.contentItem), "Magnetic page groups finish layout");
        return Render.descendants(Ui.page(appWindow)).filter(item => typeof item.title === "string" && typeof item.collapsed === "boolean" && (item.shown === true || (item.categoryId === undefined && item.visible)));
    }
    function group(id, page, tier) {
        const found = groups(page || "structure", tier || "basic").filter(item => item.categoryId === id);
        compare(found.length, 1, "Each magnetic category has one displayed group: " + id);
        found[0].collapsed = false;
        Ui.scrollIntoView(found[0]);
        verify(waitForPolish(found[0]), "The opened magnetic category completes layout");
        if (found[0].collapsible)
            tryVerify(() => Math.abs(found[0].height - (found[0].titleArea.height + found[0].spacing +
                        found[0].contentHeight + found[0].bottomPadding)) < 1, 2000,
                      "The magnetic sidebar group reaches its fully expanded bounds: " + id);
        return found[0];
    }
    function test_sidebar_categories_follow_crysta_dictionary_order() {
        const ranks = dictionaryProof.categoryRanks();
        const differences = [];
        for (const page of ["structure", "experiment"]) {
            for (const tier of ["basic", "extras"]) {
                const context = page + " " + tier;
                const shownTier = tier === "basic" ? "Basic" : "Extras";
                const listed = groups(page, tier).filter(item => item.visible &&
                    item.shownTier === shownTier && item.objectName === "group." + item.categoryId &&
                    Ui.inPane(Ui.target(item)));
                verify(listed.length >= 2, context + " renders multiple dictionary categories");
                const laidOutAll = listed.map(item => ({
                    id: item.categoryId, y: item.mapToItem(appWindow.contentItem, 0, 0).y
                })).sort((a, b) => a.y - b.y);
                // The app's own Magnetic reflections group is not a dictionary category; it comes last on Extras
                // (the owner, 2026-12-11).
                const own = laidOutAll.findIndex(item => item.id === "magnetic_reflections");
                verify(own < 0 || own === laidOutAll.length - 1, context + " lists the app's Magnetic reflections group last");
                const laidOut = laidOutAll.filter(item => item.id !== "magnetic_reflections");
                const actual = laidOut.map(item => item.id);
                compare(new Set(actual).size, actual.length, context + " lists every category once: " + actual.join(", "));
                for (let i = 0; i < laidOut.length; ++i) {
                    verify(Number.isInteger(ranks[actual[i]]), context + " category is in crysta's dictionary: " + actual[i]);
                    if (i > 0)
                        verify(laidOut[i].y > laidOut[i - 1].y, context + " gives each category a distinct position");
                }
                if (page === "structure" && tier === "extras")
                    verify(actual.includes("geom"), context + " retains the Bond settings input");
                // Within each kind the dictionary still supplies the order. The sidebar lists
                // the crystal inputs before the magnetic inputs.
                const magnetic = new Set(["space_group_magn", "parent_propagation_vector", "iso_magneticmode",
                    "atom_site_moment", "magnetic_form_factor", "parent_space_group", "space_group_magn_transforms",
                    "atom_type_scat"]);
                const listedRanks = actual.map(id => Number(magnetic.has(id)));
                if (page === "structure" && listedRanks.join(",") !== listedRanks.slice().sort().join(","))
                    differences.push(context + " interleaves crystal and magnetic groups");
                if (page !== "structure") {
                    const expected = actual.slice().sort((a, b) => ranks[a] - ranks[b]);
                    if (actual.join(",") !== expected.join(","))
                        differences.push(context + " actual [" + actual.join(", ") + "] expected [" + expected.join(", ") + "]");
                }

            }
        }
        compare(differences.length, 0, "Experiment uses the dictionary order and Structure groups crystal before magnetic: " + differences.join("; "));
    }
    function test_extra_groups_are_single_ordered_and_human_readable() {
        Session.closeProject();
        scratch = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_2k"));
        verify(Session.openProject(scratch), "The published 2.3 K example opens for the Extra sidebar check");
        tryCompare(Session.project, "calculating", false, 15000, "The example's computed Extra groups finish calculating");
        const titles = tier => groups("structure", tier)
            .filter(item => item.visible && item.listed && Ui.inPane(Ui.target(item)))
            .sort((a, b) => a.mapToItem(appWindow.contentItem, 0, 0).y -
                            b.mapToItem(appWindow.contentItem, 0, 0).y)
            .map(item => item.title.replace(/\s*\(\d+\)$/, ""));
        compare(titles("extras"), ["Scattering lengths", "Bond settings", "Magnetic form factors"],
                "The 2.3 K Extra pane lists its crystal and magnetic inputs");
        compare(titles("info"), ["Symmetry operators", "Atoms in the cell", "Bonds", "Parent space group", "Magnetic operators",
            "Moments in the cell", "Magnetic group symbols"],
                "The 2.3 K Info pane keeps calculated bonds and magnetic symbols with its other readouts");

    }
    function test_stored_magnetic_setting_transforms_are_on_info() {
        Session.closeProject();
        scratch = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/projects/pd-neut-cwl_nio-d20_synthetic/project"));
        verify(Session.openProject(scratch), "The NiO example supplies real BNS and OG setting transforms");
        tryCompare(Session.project, "calculating", false, 15000, "The magnetic setting witness finishes calculation");
        const recorded = ["parent_space_group", "space_group_magn_transforms"];
        const groupsOn = (tier, shownTier) => groups("structure", tier).filter(owner =>
            owner.visible && owner.shownTier === shownTier && Ui.inPane(Ui.target(owner)));
        for (const [tier, shownTier] of [["basic", "Basic"], ["extras", "Extras"]]) {
            const duplicates = groupsOn(tier, shownTier).filter(owner => recorded.includes(owner.categoryId));
            compare(duplicates.map(owner => owner.categoryId), [], shownTier + " does not duplicate the recorded groups");
        }
        const info = groupsOn("info", "Info");
        for (const category of recorded)
            compare(info.filter(owner => owner.categoryId === category).length, 1,
                    "Info exposes each saved magnetic record once: " + category);
    }
    function test_magnetic_operators_are_read_only() {
        const operators = group("space_group_symop_magn_operation", "structure", "info");
        let table = null;
        tryVerify(() => {
            table = Render.descendants(operators).find(item => item.visible && item.count > 1 &&
                typeof item.itemAtIndex === "function");
            return table !== undefined;
        }, 3000, "The real Info table lists the magnetic operators");
        for (let i = 0; i < table.count; ++i) {
            const row = revealMagneticRow(table, i);
            verify(Render.texts(row).some(cell => /^[^,]*[xyz][^,]*,/.test(cell.text)),
                   "Each operator row visibly displays its coordinate expression");
            const editors = Render.descendants(row).filter(item => item.visible &&
                (typeof item.selectAll === "function" || typeof item.currentIndex === "number"));
            for (const cell of editors)
                verify(cell.readOnly === true || !cell.enabled,
                       "The magnetic operator field is read-only: " + cell.objectName);
        }
    }
    function revealMagneticRow(table, index) {
        tryVerify(() => {
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(index);
            if (row)
                Ui.scrollIntoView(row);
            return row && row.index === index && Ui.rendered(row);
        }, 2000, "The actual magnetic table exposes row " + index + " before inspection");
        appWindow.update();
        verify(waitForRendering(table, 2000), "The revealed magnetic row is drawn before its cells are inspected: " + index);
        const row = table.itemAtIndex(index);
        verify(row && row.index === index && Ui.rendered(row), "The drawn magnetic row still has its requested index: " + index);
        return row;
    }
    function test_main_order_all_sites_ids_ions_and_symmetry_form() {
        click("appBar.tab.structure");
        const pane = Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
        const structure = Session.project.currentStructure;
        verify(!structure.modeFamilies.includes("mag"), "The opened CoSiO uses atom-based magnetic moments");
        compare(structure.symmetryModes.modeCount, 0, "ADR-0078 leaves atom-based magnetic mode rows empty");
        const shown = Render.descendants(pane)
            .filter(item => item.categoryId !== undefined && item.shown);
        verify(!shown.some(item => item.categoryId === "iso_magneticmode"),
               "The atom-based CoSiO structure has no Symmetry modes group on Main");
        const ids = shown.filter(item => Ui.inPane(Ui.target(item)))
            .sort((left, right) => left.mapToItem(pane, 0, 0).y - right.mapToItem(pane, 0, 0).y)
            .map(item => item.categoryId);
        compare(ids.slice(0, 3), ["cell", "atom_site", "atom_site_aniso"],
                "ADR-0118: crystal inputs precede every magnetic group");
        compare(ids,
                ["cell", "atom_site", "atom_site_aniso", "space_group_magn", "parent_propagation_vector", "atom_site_moment"],
                "Magnetic Main substitutes the magnetic space group and preserves the remaining group order");
        const moments = group("atom_site_moment");
        const table = Render.descendants(moments).find(item => item.sourceModel !== undefined && typeof item.itemAtIndex === "function");
        verify(table !== undefined, "Moments uses the shared row table");
        compare(table.count, 6, "Moments lists all six atom sites, including sites without a moment");
        verify(/\(6\)/.test(moments.title), "The moments header reports its actual row count");
        const headers = Render.cells(table.headerItem).filter(item => item.visible && item.width > 1);
        verify(headers.some(item => String(item.text).toLowerCase() === "id"), "The first identity column is id, as in Atomic displacement");
        verify(!headers.some(item => String(item.text).toLowerCase() === "label"), "The preview label heading is replaced by id");
        verify(!headers.some(item => /[μµ]B|Bohr/.test(String(item.text))), "Moment units follow shared field tooltips rather than custom column headings");
        const forms = Render.descendants(moments).filter(item => /symmform|symmetry.?form/i.test(item.objectName || ""));
        verify(forms.length > 0, "The derived symmetry form is displayed");
        verify(forms.every(item => !("readOnly" in item) || item.readOnly || !item.enabled), "Symmetry form is read-only in every displayed editor");
        const displacement = group("atom_site_aniso");
        verify(/\(6\)/.test(displacement.title), "Atomic displacement reports all six site rows instead of zero");
    }
    function directMomentInput(structure) {
        const direct = structure.replace(/^_parent_space_group\..*\n/gm, "")
            .replace(/^loop_\n_parent_propagation_vector\.id\n_parent_propagation_vector\.kxkykz\n1 0,0,0\n/m, "");
        verify(direct !== structure, "The directly editable witness retains its signed operators without a mode basis");
        return direct;
    }
    function openMonoclinicMomentWitness(withUncertainty = true, moment = null) {
        Session.closeProject();
        const file = "structures/cosio.edi";
        let fixture = directMomentInput(Probe.readFile("tests/fixtures/magnetic_pnma/moment-forms-monoclinic.edi"));
        if (!withUncertainty)
            fixture = fixture.replace(/^CoWitness 9\.92820323.*$/m, "CoWitness 9.928 4.125 13.856");
        if (moment !== null) {
            const authoredMoment = /^CoWitness 9\.92820323.*$/m;
            verify(authoredMoment.test(fixture), "The bounded edit replaces the authored moment row");
            fixture = fixture.replace(authoredMoment, moment);
        }
        verify(fixture.length > 0 && SettingsProof.write(scratch, file, fixture),
               "The test installs its independent monoclinic moment witness");
        verify(Session.openProject(scratch), "The monoclinic cobalt witness opens in the app");
        tryCompare(Session.project, "calculating", false, 15000, "The monoclinic calculation finishes");
        tryVerify(() => appWindow.pagesWanted > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The monoclinic witness builds its workflow pages");
        return file;
    }
    function momentSelector(moments = group("atom_site_moment")) {
        const box = findChild(moments, "atomSiteMoments.form");
        verify(box && box.visible, "The group exposes its real moments-as selector");
        compare(Array.from({length: box.count}, (_, i) => box.textAt(i)), ["Crystal axes", "Cartesian", "Spherical"],
                "The selector offers all three coordinate forms");
        return {box, moments};
    }
    function momentFormView(form, requireEditable = false, owner = undefined) {
        const {box, moments} = momentSelector(owner);
        const index = ["Crystal axes", "Cartesian", "Spherical"].indexOf(form);
        if (box.currentIndex !== index)
            box.activated(index);
        tryCompare(box, "currentText", form, 3000, "The selected coordinate form is displayed");
        let table = null;
        tryVerify(() => {
            table = Render.descendants(moments).find(item => item.visible && item.headerItem &&
                typeof item.itemAtIndex === "function" && item.itemAtIndex(0));
            return table !== undefined;
        }, 3000, "The selected coordinate form renders its actual table and first moment row");
        appWindow.update();
        verify(waitForRendering(table, 5000), "The selected moment table reaches a rendered layout");
        const row = table.itemAtIndex(0);
        const headers = Array.from(table.headerItem.contentRowData).filter(cell => cell.visible);
        const crystalAxes = form === "Crystal axes";
        const modulus = findChild(row, crystalAxes ? "atomSiteMoment.modulus.0" : "atomSiteMoment.formModulus.0");
        const editors = (crystalAxes ? ["mx", "my", "mz"] : ["form.0", "form.1", "form.2"])
            .map(name => findChild(row, "atomSiteMoment." + name + ".0"));
        verify(editors.every(cell => cell && cell.visible && (!requireEditable ||
                   (cell.enabled && (crystalAxes ? cell.clickOpensMenu : cell.editable)))),
               form + " presents all three coordinates with the requested editability: " +
               editors.map(cell => cell ? [cell.visible, cell.enabled, cell.editable, cell.clickOpensMenu] : "missing") +
               "; mode count " + Session.project.currentStructure.symmetryModes.modeCount);
        return {box, moments, table, headers, modulus, editors};
    }
    function readMomentToken(text) {
        const match = String(text).trim().replace(/−/g, "-")
            .match(/^([+-]?\d+(?:\.(\d+))?)(?:\(\d+(?:\.\d+)?\))?(?:[eE]([+-]?\d+))?°?$/);
        verify(match !== null, "The displayed moment cell has a numeric value: " + text);
        const scale = Math.pow(10, Number(match[3] || 0));
        const unit = scale * Math.pow(10, -(match[2] || "").length);
        return {value: Number(match[1]) * scale, unit};
    }
    function momentNear(token, expected, reason) {
        verify(Math.abs(token.value - expected) <= token.unit / 2 + 1e-7,
               reason + " expected " + expected + " observed " + token.value);
    }
    function twoDigitSuUnit(su) {
        const unit = Math.pow(10, Math.floor(Math.log10(su)) - 1);
        return Math.ceil(su / unit - 1e-9) === 100 ? 10 * unit : unit;
    }
    function test_magnetic_numeric_cells_draw_the_full_value_and_uncertainty() {
        Session.closeProject();
        const path = "structures/cosio.edi";
        const cobalt = Probe.readFile("tests/fixtures/magnetic_pnma/cosio-2k-reference.edi")
            .replace(/^Co1 0\.701.*$/m, "Co1 1.500(29) 2.800(29) -0.697(29) Mx,My,Mz")
            .replace(/^Co2 0 2\.967.*$/m, "Co2 0 2.640(44) 0 0,My,0");
        verify(cobalt.includes("1.500(29)") && cobalt.includes("2.640(44)") && SettingsProof.write(scratch, path, cobalt),
               "The frozen cobalt witness carries independent decimal values and uncertainties");
        verify(Session.openProject(scratch), "The cobalt clipping witness opens at the default sidebar width");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The reopened project builds its actual sidebar");
        const moments = group("atom_site_moment");
        const table = Render.descendants(moments).find(item => item.visible && item.headerItem &&
            typeof item.itemAtIndex === "function");
        verify(table && table.count >= 2, "The real moments table displays both cobalt rows");

        // The orthogonal norm of (1.500,2.800,-0.697) rounds to 3.252. Equal
        // component uncertainties propagate unchanged to its norm. Co2 lies on y.
        const expected = [[["1.500", "0.029"], ["2.800", "0.029"], ["-0.697", "0.029"], ["3.252", "0.029"]],
                          [["0", ""], ["2.640", "0.044"], ["0", ""], ["2.640", "0.044"]]];
        const issues = [];
        for (const [rowIndex, values] of expected.entries()) {
            table.positionViewAtIndex(rowIndex, ListView.Contain);
            table.forceLayout();
            tryVerify(() => table.itemAtIndex(rowIndex) !== null, 2000, "The actual cobalt row is materialised");
            appWindow.update();
            verify(waitForRendering(table, 5000), "The cobalt row reaches a rendered frame at the default width");
            for (const [columnIndex, column] of ["mx", "my", "mz", "modulus"].entries()) {
                const cell = findChild(table.itemAtIndex(rowIndex), "atomSiteMoment." + column + "." + rowIndex);
                verify(cell !== null, "The cobalt row has the numeric column " + column);
                const [value, uncertainty] = values[columnIndex];
                const label = "Co" + (rowIndex + 1) + " " + column;
                issues.push(...Ink.problems(cell, value, label));
                const popup = momentPopup(cell);
                const field = Ui.parameterPopupItem(test, cell, popup, "su");
                verify(field && field.visible, label + " has a visible uncertainty field");
                if (uncertainty)
                    issues.push(...Ink.problems(field, uncertainty, label + " s.u."));
                else
                    compare(field.text, "", label + " has no uncertainty");
                popup.close();
                tryCompare(popup, "visible", false, 2000, "The uncertainty popup releases the next cell");
            }
        }
        compare(issues.length, 0, "Every cobalt cell draws its full value and uncertainty: " + issues.join("; "));
    }
    function covarianceMomentWitness(kind) {
        Session.closeProject();
        const project = Probe.readFile("tests/fixtures/magnetic_pnma/app-project/project.edi");
        verify(project.length > 0 && SettingsProof.write(scratch, "project.edi", project + "\n_su_format.rule iucr_99\n"),
               "The witness explicitly uses upward rounding to two uncertainty digits");
        let structure = Probe.readFile("tests/fixtures/magnetic_pnma/moment-forms-monoclinic.edi");
        if (kind === "fitted" || kind === "fitted-zero") {
            structure = structure.replace("_cell.angle_beta 120", "_cell.angle_beta 120.0(20)");
            const fit = Probe.readFile("tests/fixtures/magnetic_pnma/moment-known-covariance.edi");
            verify(fit.length > 0 && SettingsProof.write(scratch, "analysis/analysis.edi", fit),
                   "The project includes the independent fitted covariance record");
        }
        if (kind === "zero" || kind === "pole") {
            structure = structure.replace("_cell.angle_beta 120", "_cell.angle_beta 90")
                .replace(/^CoWitness 9\.92820323.*$/m, "CoWitness 0.0(1) 0.0(2) " +
                         (kind === "pole" ? "2.0(3)" : "0.0(3)"));
        }
        if (kind === "fitted-zero") {
            structure = structure.replace(/^CoWitness 9\.92820323.*$/m,
                                          "CoWitness 0.0(1) 0.0(2) 0.0(3)");
        }
        verify(structure.length > 0 && SettingsProof.write(scratch, "structures/cosio.edi", structure),
               "The scratch project carries the intended magnetic uncertainty witness");
        verify(Session.openProject(scratch), "The independent moment and fit-record fixture opens: " + Session.lastError);
        tryCompare(Session.project, "calculating", false, 15000, "The witness finishes calculating");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The witness builds the production Structure workflow");
    }
    function momentTooltip(cell) {
        return [cell, ...Render.descendants(cell)].map(item => item.ToolTip?.text)
            .filter(Boolean).join(" ");
    }
    function displayedMomentUncertainty(text) {
        const token = String(text).trim().match(/^[+−-]?\d+(?:\.(\d+))?\((\d+)\)(?:[eE]([+-]?\d+))?$/);
        if (!token)
            return null;
        const unit = Math.pow(10, Number(token[3] || 0) - (token[1] || "").length);
        return {value: Number(token[2]) * unit, unit};
    }
    function momentPopup(cell) {
        tryVerify(() => {
            Ui.scrollIntoView(cell);
            return Ui.exposed(cell);
        }, 3000, "The moment column is exposed after the sidebar settles: " + cell.objectName);
        return Ui.parameterPopup(test, cell);
    }
    function momentUncertainty(cell) {
        const popup = momentPopup(cell);
        const field = Ui.parameterPopupItem(test, cell, popup, "su");
        verify(field && field.visible, "The moment popup shows its own s.u. field: " + cell.objectName);
        const text = field.text;
        popup.close();
        tryCompare(popup, "visible", false, 2000, "The moment popup releases input for the next field");
        return text;
    }
    // A value whose uncertainty the fit could not give: the popup shows the warning icon and its reason, no word.
    function verifyNoMomentUncertainty(cell, message) {
        const popup = momentPopup(cell);
        const field = Ui.parameterPopupItem(test, cell, popup, "su");
        const mark = Ui.parameterPopupItem(test, cell, popup, "noSu");
        verify(field && mark && Ui.rendered(mark), message + ": the popup marks the missing uncertainty");
        compare(field.text, "", message + ": no word and no number beside the mark");
        const reason = mark.reason;
        popup.close();
        tryCompare(popup, "visible", false, 2000, "The moment popup releases input for the next field");
        verify(/s\.u\./i.test(reason), message + ": the mark says why: " + reason);
        verify(momentTooltip(cell).includes(reason), message + ": the table's tooltip gives the same reason: " + momentTooltip(cell));
        verify(!displayedMomentUncertainty(cell.text), message + ": the table shows no uncertainty: " + cell.text);
    }
    function matchesRoundedMomentUncertainty(text, expected) {
        const observed = readMomentToken(text);
        const unit = twoDigitSuUnit(expected);
        const rounded = Math.ceil(expected / unit - 1e-9) * unit;
        return Math.abs(observed.unit - unit) < 1e-12 && Math.abs(observed.value - rounded) < 1e-8;
    }
    function momentValueEditor(cell) {
        const popup = momentPopup(cell);
        const field = Ui.parameterPopupItem(test, cell, popup, "value");
        verify(field && field.visible && !field.readOnly, "The converted component exposes an editable popup value");
        Ui.focusParameter(test, field);
        return {popup, field};
    }
    function enterMomentValue(field, value) {
        field.selectAll();
        for (const ch of String(value))
            keyClick(ch === "-" ? Qt.Key_Minus : Qt.Key_0 + Number(ch));
        compare(Number(field.text), value, "The complete requested moment is typed before Return");
        keyClick(Qt.Key_Return);
    }
    function test_derived_moment_uncertainties_use_the_applicable_covariance_data() {
        return [{tag: "fitted", kind: "fitted"}, {tag: "fallback", kind: "fallback"}];
    }
    function test_derived_moment_uncertainties_use_the_applicable_covariance(data) {
        covarianceMomentWitness(data.kind);
        const fitted = data.kind === "fitted";
        if (fitted) {
            const chart = Session.project.correlations;
            tryCompare(chart, "available", 4, 3000, "The app reads all four independent fitted covariance axes");
            const labels = Array.from(chart.labels);
            const byName = name => labels.findIndex(label => label.endsWith(name));
            const x = byName(".crystalaxis_x"), z = byName(".crystalaxis_z"), beta = byName(".angle_beta");
            verify(Math.min(x, z, beta) >= 0, "The fit record contains moment components and the fitted beta");
            const rho = (a, b) => chart.values[Math.max(a,b) * labels.length + Math.min(a,b)];
            compare(rho(x, z), .55, "The fitted source retains the signed x–z correlation");
            compare(rho(z, beta), -.35, "The fitted source retains the moment–cell correlation");
        }
        // At beta=120°, Cartesian (X,Y,Z)=(3,4,12). Differentiate
        // (A + C cos beta, B, C sin beta) with respect to (A,B,C,beta in degrees).
        const degree = Math.PI / 180;
        const root3 = Math.sqrt(3);
        const cartesian = [[1,0,-.5,-12*degree], [0,1,0,0], [0,0,root3/2,-4*root3*degree]];
        // Gradients of modulus, polar and azimuthal angle in the Cartesian frame.
        const spherical = [[3/13,4/13,12/13],
                           [36/(5*169*degree),48/(5*169*degree),-5/(169*degree)],
                           [-4/(25*degree),3/(25*degree),0]];
        const compose = grad => cartesian[0].map((_, i) =>
            grad.reduce((sum, value, j) => sum + value * cartesian[j][i], 0));
        const su = [.1,.2,.3,fitted ? 2 : 0];
        const correlations = [[1,-.25,.55,.2], [-.25,1,.15,.4],
                              [.55,.15,1,-.35], [.2,.4,-.35,1]];
        const uncertainty = grad => Math.sqrt(grad.reduce((variance, a, i) =>
            variance + grad.reduce((sum, b, j) =>
                sum + a * b * su[i] * su[j] * (i === j ? 1 : fitted ? correlations[i][j] : 0),
                0), 0));
        const errors = [];
        function check(cell, expected, name) {
            const uncertaintyText = momentUncertainty(cell);
            if (!matchesRoundedMomentUncertainty(uncertaintyText, expected))
                errors.push(name + " shows " + uncertaintyText + ", expected s.u. " + expected.toFixed(6));
            const tooltip = momentTooltip(cell);
            const reason = fitted ? /covariance/i : /uncorrelated|independent/i;
            if (!reason.test(tooltip))
                errors.push(name + " tooltip lacks the uncertainty source: " + tooltip);
        }
        for (const [form, gradients, names] of [
            ["Cartesian", cartesian, ["Mx", "My", "Mz"]],
            ["Spherical", spherical.map(compose), ["Modulus", "Polar", "Azimuthal"]]
        ]) {
            const {editors, modulus} = momentFormView(form);
            for (let i = 0; i < gradients.length; ++i)
                check(editors[i], uncertainty(gradients[i]), form + " " + names[i]);
            if (form === "Cartesian")
                check(modulus, uncertainty(compose(spherical[0])), "Cartesian |M|");
        }
        const crystal = momentFormView("Crystal axes");
        check(crystal.modulus, uncertainty(compose(spherical[0])), "Crystal axes |M|");
        compare(errors.length, 0, "Every derived moment uses the applicable hand Jacobian propagation: " + errors.join("; "));
    }
    function test_undetermined_moment_angles_have_no_uncertainty_data() {
        return [{tag: "zero", kind: "zero"}, {tag: "pole", kind: "pole"}];
    }
    function test_undetermined_moment_angles_have_no_uncertainty(data) {
        covarianceMomentWitness(data.kind);
        const {editors} = momentFormView("Spherical", false);
        const angles = data.kind === "pole" ? [2] : [1, 2];
        verifyUndeterminedAngles(editors, angles);
    }
    function test_zero_moment_modulus_uses_the_fitted_bound() {
        covarianceMomentWitness("fitted-zero");
        // Before: an M-squared bound. ADR-0111 point 4 supersedes that bound:
        // at M=0 the norm derivative is undefined, even with finite component s.u.s.
        for (const form of ["Spherical", "Crystal axes", "Cartesian"]) {
            const {editors, modulus} = momentFormView(form, false);
            const cell = form === "Spherical" ? editors[0] : modulus;
            compare(readMomentToken(cell.text).value, 0, form + " displays the zero modulus");
            verifyNoMomentUncertainty(cell, "ADR-0111 zero modulus has an explicitly undefined s.u. in " + form);
            if (form === "Spherical")
                verifyUndeterminedAngles(editors, [1, 2]);
        }
    }
    function test_relation_graph_uncertainty_states_data() {
        return ["fixed", "undefined", "missing-pair", "correlated", "unrelated-undefined",
                "tied", "undefined-tied", "chain", "cross-undefined", "constant", "symmetry-tied", "cell-chain", "cell-chain-undefined"]
            .map(kind => ({tag: kind, kind}));
    }
    function test_relation_graph_uncertainty_states(data) {
        Session.closeProject();
        const base = "tests/fixtures/magnetic_pnma/uncertainty-states/" + data.kind;
        const project = Probe.readFile("tests/fixtures/magnetic_pnma/app-project/project.edi");
        verify(SettingsProof.write(scratch, "project.edi", project + "\n_su_format.rule iucr_99\n") &&
               SettingsProof.write(scratch, "structures/cosio.edi", Probe.readFile(base + "-structure.edi")) &&
               SettingsProof.write(scratch, "analysis/analysis.edi", Probe.readFile(base + "-analysis.edi")),
               "ADR-0111 the app receives the literal seed and relation-graph witness");
        const unknown = ["undefined", "missing-pair", "undefined-tied", "cross-undefined", "cell-chain-undefined"].includes(data.kind);
        const norm = ["tied", "undefined-tied", "chain", "symmetry-tied"].includes(data.kind) ? 1 : Math.SQRT2;
        const sigma = data.kind === "cell-chain" ? .2 * (1 - Math.PI / 18) / Math.SQRT2 :
            ["correlated", "unrelated-undefined"].includes(data.kind) ? Math.sqrt(.095) :
            ["tied", "chain", "symmetry-tied"].includes(data.kind) ? .2 : .2 / Math.SQRT2;
        for (let save = 0; save < 2; ++save) {
            verify(Session.openProject(scratch), "ADR-0111 the uncertainty witness opens and reloads: " + Session.lastError);
            tryCompare(Session.project, "calculating", false, 15000, "The uncertainty witness finishes calculating");
            tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                      10000, "The actual moment controls are built");
            const moments = group("atom_site_moment");
            for (const form of ["Crystal axes", "Cartesian", "Spherical"]) {
                const {editors, modulus} = momentFormView(form, false, moments);
                const cell = form === "Spherical" ? editors[0] : modulus;
                momentNear(readMomentToken(cell.text), norm, "ADR-0111 the declared moment determines its norm");
                if (unknown)
                    verifyNoMomentUncertainty(cell, "ADR-0111 relevant undefined or missing covariance is visible, never zero: " + data.kind + " " + form);
                else {
                    const uncertaintyText = momentUncertainty(cell);
                    verify(matchesRoundedMomentUncertainty(uncertaintyText, sigma),
                           "ADR-0111 the full seed Jacobian gives modulus s.u. " + sigma + ": " + data.kind + " " + form + " " + uncertaintyText);
                }
            }
            Ui.saveProject(this, Session, "ADR-0111 each uncertainty state saves through the production app");
            Session.closeProject();
        }
    }
    function verifyUndeterminedAngles(editors, angles) {
        const errors = [];
        for (const angle of angles) {
            const cell = editors[angle];
            const tooltip = momentTooltip(cell);
            if (!/undetermined/i.test(cell.text + " " + tooltip) ||
                displayedMomentUncertainty(cell.text) || /(?:s\.u\.|uncertainty)\s*[:=]?\s*[+−-]?\d/i.test(tooltip))
                errors.push("angle " + angle + " shows " + cell.text + " with tooltip " + tooltip);
        }
        compare(errors.length, 0, "An undetermined spherical angle has no numeric s.u.: " + errors.join("; "));
    }
    function test_moment_form_layout_and_alignment() {
        openMonoclinicMomentWitness();
        const differences = [];
        for (const form of ["Crystal axes", "Cartesian", "Spherical"]) {
            const {box, moments, table, headers, modulus, editors} = momentFormView(form);
            const names = headers.map(cell => String(cell.text));
            const magCount = names.filter(name => /^\|\s*M\s*\|$/.test(name)).length;
            if (magCount !== 1 || (form === "Spherical" && modulus?.visible))
                differences.push(form + " shows " + magCount + " magnitude headers or a repeated magnitude cell");
            const magnitude = form === "Spherical" ? editors[0] : modulus;
            if (!magnitude || magnitude.horizontalAlignment !== Text.AlignRight)
                differences.push(form + " magnitude is not right aligned");
            if (Math.abs(box.width - table.width) > 1 ||
                Math.abs(box.mapToItem(moments, 0, 0).x - table.mapToItem(moments, 0, 0).x) > 1)
                differences.push(form + " selector width " + box.width + " differs from group content " + table.width);
            if (box.label !== "Moments as" ||
                box.mapToItem(moments, 0, box.height).y > table.mapToItem(moments, 0, 0).y + 1)
                differences.push(form + " selector is not labelled and placed above the table");
            if (form !== "Spherical" && magnitude) {
                const widths = editors.concat([magnitude]).map(cell => cell.width);
                if (Math.max(...widths) - Math.min(...widths) > 1)
                    differences.push(form + " component and magnitude widths differ: " + widths.join(", "));
            }
            if (names[names.length - 1] !== "Symmetry")
                differences.push("the last " + form + " column is " + names[names.length - 1]);
            if (form === "Cartesian" && (!names.includes("Mx (x ‖ a)") || !names.includes("Mz (z ‖ c*)")))
                differences.push("Cartesian headers do not use U+2016: " + names.join(", "));
        }
        compare(differences.length, 0, "Moment table layout follows the approved forms: " + differences.join("; "));
    }
    function test_derived_moments_use_component_decimals_without_uncertainty() {
        openMonoclinicMomentWitness(false);
        const cartesian = [9.928 - 13.856 / 2, 4.125, 13.856 * Math.sqrt(3) / 2];
        const [x, y, z] = cartesian;
        const norm = Math.hypot(x, y, z);
        const spherical = [norm, Math.atan2(Math.hypot(x, y), z) * 180 / Math.PI,
                           Math.atan2(y, x) * 180 / Math.PI];
        const differences = [];
        for (const form of ["Crystal axes", "Cartesian", "Spherical"]) {
            const {modulus, editors} = momentFormView(form);
            const cells = form === "Crystal axes" ? [[modulus, norm]] :
                form === "Cartesian" ? editors.map((cell, i) => [cell, cartesian[i]]).concat([[modulus, norm]]) :
                editors.map((cell, i) => [cell, spherical[i]]);
            for (const [cell, expected] of cells) {
                verify(cell && cell.visible, form + " shows each derived value");
                const token = readMomentToken(cell.text);
                // The numeric value still rounds at three decimal places. The
                // unlabeled zeroes at the end of a rounded number are suppressed.
                const printed = expected.toFixed(3).replace(/\.?0+$/, "");
                if (token.value !== Number(printed) || Math.abs(token.value - expected) > .0005001 ||
                        token.unit !== readMomentToken(printed).unit || cell.uncertainty !== "")
                    differences.push(form + " shows " + cell.text + " for " + expected.toFixed(3));
                differences.push(...Ink.problems(cell, cell.text, form));
            }
        }
        compare(differences.length, 0, "Derived values inherit three input decimals without s.u.: " + differences.join("; "));
    }
    function test_monoclinic_moment_form_selector_edits_and_saves_crystal_axes() {
        // ADR-0010 bounds all stored components. Keep the nonorthogonal
        // transform and independent uncertainties with a seed already at the
        // writer's uncertainty precision, so saving preserves the model.
        const structureFile = openMonoclinicMomentWitness(
            true, "CoWitness 8.20(10) 4.00(20) 10.40(30)");
        momentNear(readMomentToken("13.00(22)"), 13, "Bracketed uncertainty preserves the preceding magnitude");
        const moments = group("atom_site_moment");
        function inspect(form, components, magnitude, uncertainties, modulusUncertainty) {
            const {headers, modulus, editors} = momentFormView(form, true, moments);
            const crystalAxes = form === "Crystal axes";
            const spherical = form === "Spherical";
            compare(headers.filter(cell => /^\|\s*M\s*\|$/.test(String(cell.text).trim())).length,
                    1, "Each form displays the magnitude once");
            if (!spherical) {
                verify(modulus && modulus.visible && modulus.readOnly,
                       "The Cartesian and crystal-axis magnitude cells are read-only");
                const token = readMomentToken(modulus.text);
                momentNear(token, magnitude, form + " reports the physical moment norm");
                if (modulusUncertainty !== undefined) {
                    verify(Math.abs(token.unit - twoDigitSuUnit(modulusUncertainty)) < 1e-12,
                           form + " displays the norm at its propagated uncertainty precision");
                    verify(matchesRoundedMomentUncertainty(momentUncertainty(modulus), modulusUncertainty),
                           form + " shows the independently propagated norm uncertainty in its popup");
                }
            }
            for (let axis = 0; axis < 3; ++axis) {
                const cell = editors[axis];
                const token = readMomentToken(cell.text);
                momentNear(token, components[axis], form + " displays component " + axis + " in its selected basis");
                if (uncertainties && crystalAxes) {
                    verify(cell.item.fileSu !== "", form + " shows a separate uncertainty for component " + axis);
                    momentNear(readMomentToken(cell.item.fileSu), uncertainties[axis],
                               form + " shows the independently referenced uncertainty of component " + axis);
                } else if (uncertainties) {
                    verify(Math.abs(token.unit - twoDigitSuUnit(uncertainties[axis])) < 1e-12,
                           form + " displays component " + axis + " at its propagated uncertainty precision");
                    verify(matchesRoundedMomentUncertainty(momentUncertainty(cell), uncertainties[axis]),
                           form + " renders the independently propagated uncertainty of component " + axis);
                }
            }
            return editors;
        }
        const root3 = Math.sqrt(3);
        const crystal = [8.2, 4, 10.4];
        const zBefore = 5.2 * root3;
        const normBefore = Math.hypot(3, 4, zBefore);
        const degrees = 180 / Math.PI;
        const spherical = y => [Math.hypot(3, y, zBefore), Math.atan2(Math.hypot(3, y), zBefore) * degrees,
                                Math.atan2(y, 3) * degrees];
        // Differentiate r, theta and phi in the crystal basis
        // X=A-C/2, Y=B, Z=C*sqrt(3)/2, with independent crystal s.u. (0.1,0.2,0.3).
        const sphericalSu = [
            Math.hypot(0.3, 0.8, 0.3 * (-1.5 + zBefore * root3 / 2)) / normBefore,
            degrees * Math.hypot(0.1 * zBefore * 3 / 5, 0.2 * zBefore * 4 / 5,
                                  0.3 * (-zBefore * 3 / 10 - 2.5 * root3)) / (normBefore * normBefore),
            degrees * Math.hypot(0.1 * 4, 0.2 * 3, 0.3 * 2) / 25
        ];
        inspect("Crystal axes", crystal, normBefore, [0.1, 0.2, 0.3], sphericalSu[0]);
        inspect("Spherical", spherical(4), normBefore, sphericalSu);
        const cartesian = inspect("Cartesian", [3, 4, zBefore], normBefore,
                                  [Math.hypot(0.1, 0.15), 0.2, 0.15 * root3], sphericalSu[0]);
        const y = cartesian[1];
        const {popup, field} = momentValueEditor(y);
        enterMomentValue(field, 6);
        popup.close();
        tryCompare(popup, "visible", false, 2000, "The accepted edit closes the clicked component popup");
        tryVerify(() => readMomentToken(y.text).value === 6, 3000,
                  "The Cartesian Y edit commits exactly 6 μB to the moment");
        const components = Probe.rows(Session.project.parameters)
            .filter(row => row.category === "atom_site_moment" && row.rowLabel === "CoWitness");
        compare(components.find(row => row.name === "crystalaxis_y").parameter.value, 6,
                "The edited Y is stored exactly in the crystal-axis model");
        const changed = spherical(6);
        inspect("Crystal axes", [crystal[0], 6, crystal[2]], changed[0]);
        inspect("Spherical", changed, changed[0]);
        Ui.saveProject(this, Session, "The edited spherical view saves the project");
        const saved = SettingsProof.text(scratch, structureFile);
        for (const axis of ["x", "y", "z"])
            verify(saved.includes("_atom_site_moment.crystalaxis_" + axis), "The saved moment has its crystal-axis " + axis + " column");
        verify(!/_atom_site_moment[._]Cartn_/i.test(saved),
               "Selecting a displayed moment form does not add Cartesian inputs to the saved structure");
        const momentLoop = saved.split(/^\s*loop_\s*$/m)
            .find(block => /^\s*_atom_site_moment\.label\s*$/m.test(block));
        verify(momentLoop !== undefined, "The saved structure contains the canonical moment loop");
        const tags = [];
        const rows = [];
        for (const line of momentLoop.trim().split(/\r?\n/)) {
            const field = line.trim();
            if (field.startsWith("_atom_site_moment."))
                tags.push(field);
            else if (field.startsWith("CoWitness "))
                rows.push(field.split(/\s+/));
        }
        compare(rows.length, 1, "The canonical moment loop saves one row for the edited site");
        const written = [];
        for (const [i, axis] of ["x", "y", "z"].entries()) {
            const column = tags.indexOf("_atom_site_moment.crystalaxis_" + axis);
            verify(column >= 0, "The saved crystal-axis column identifies its numeric field");
            const component = readMomentToken(rows[0][column].replace(/\(\)$/, ""));
            momentNear(component, [crystal[0], 6, crystal[2]][i],
                       "The saved crystal-axis value preserves the cross-view edit");
            written.push(component.value);
        }
        compare(written[1], 6, "The literal saved crystal-axis Y is exactly the accepted value");
        const [a, b, c] = written;
        const x = a - c / 2;
        const z = c * root3 / 2;
        const derived = [Math.hypot(x, b, z), Math.atan2(Math.hypot(x, b), z) * degrees,
                         Math.atan2(b, x) * degrees];
        for (const [i, component] of ["modulus", "polar", "azimuthal"].entries()) {
            const column = tags.indexOf("_atom_site_moment.spherical_" + component);
            verify(column >= 0, "The saved structure includes the derived spherical " + component);
            momentNear(readMomentToken(rows[0][column].replace(/\(\)$/, "")), derived[i],
                       "The independently converted spherical output agrees with the saved crystal components");
        }
        inspect("Cartesian", [3, 6, zBefore], changed[0]);
        Ui.saveProject(this, Session, "The structure also saves while Cartesian is selected");
        compare(SettingsProof.text(scratch, structureFile), saved,
                "Switching the displayed form changes neither saved crystal inputs nor derived spherical results");
        inspect("Spherical", changed, changed[0]);
        Ui.saveProject(this, Session, "The final Spherical display preference saves with the unchanged structure");
        Session.closeProject();
        verify(Session.openProject(scratch), "The saved monoclinic project reopens");
        tryCompare(momentSelector().box, "currentText", "Spherical", 3000, "The form choice persists as a project view preference");
    }
    function test_converted_forbidden_direction_refuses_data() {
        return [{tag: "polar", form: "Spherical", axis: 1, value: 0},
                {tag: "cartesian", form: "Cartesian", axis: 2, value: 1},
                {tag: "negative-modulus", form: "Spherical", axis: 0, value: -1},
                {tag: "polar-range", form: "Spherical", axis: 1, value: 181}];
    }
    function test_converted_forbidden_direction_refuses(data) {
        Session.closeProject();
        const file = "structures/cosio.edi";
        const direct = directMomentInput(SettingsProof.text(scratch, file));
        verify(SettingsProof.write(scratch, file, direct) && Session.openProject(scratch),
               "The cobalt refusal fixture keeps its original magnetic symmetry and opens without a mode basis");
        tryCompare(Session.project.currentStructure.symmetryModes, "modeCount", 0, 3000,
                   "The cobalt refusal fixture reaches direct component editing");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The directly editable cobalt fixture builds its application pages");
        const {table} = momentFormView(data.form, true);
        const cell = findChild(table.itemAtIndex(1), "atomSiteMoment.form." + data.axis + ".1");
        verify(cell && cell.visible, "The symmetry-restricted cobalt row has its converted component");
        Ui.saveProject(this, Session, "The pre-edit model saves its exact moment state");
        const before = SettingsProof.text(scratch, "structures/cosio.edi");
        const {field} = momentValueEditor(cell);
        enterMomentValue(field, data.value);
        renderedRefusal(text => /symmetry|cannot|invalid|range|positive|negative|polar|modulus|angle|direction/i.test(text),
                        "impossible direction or invalid spherical value");
        Ui.saveProject(this, Session, "The refused edit still permits saving");
        compare(SettingsProof.text(scratch, "structures/cosio.edi"), before,
                "Refusing a converted edit preserves all canonical moment values and flags");
    }
    function test_symmetry_form_column_has_room_and_a_gap_after_mz() {
        const moments = group("atom_site_moment");
        const form = findChild(moments, "atomSiteMoment.symmform.0");
        const mx = findChild(moments, "atomSiteMoment.mx.0");
        const my = findChild(moments, "atomSiteMoment.my.0");
        const magnitude = findChild(moments, "atomSiteMoment.modulus.0");
        verify(form && mx && my && magnitude, "The first cobalt row lays out symmetry after its magnitude");
        verify(form.readOnly, "The wider symmetry form remains read-only");
        compare(form.horizontalAlignment, Text.AlignLeft, "The symmetry form follows the text column alignment");
        const em = form.font.pixelSize;
        verify(form.width >= form.implicitWidth - 1 && form.x + form.width <= form.parent.width + 1,
               "The symmetry column fits its contents inside the row");
        verify(form.parent.width - form.x - form.width > 1,
               "The row retains slack after the content-sized symmetry column");
        function extent(input) {
            const first = input.positionToRectangle(0);
            const last = input.positionToRectangle(input.text.length);
            return [input.mapToItem(moments, first.x, 0).x,
                    input.mapToItem(moments, last.x, 0).x];
        }
        const gap = (left, right) => extent(right)[0] - extent(left)[1];
        const normal = gap(mx, my);
        const separated = gap(magnitude, form);
        verify(separated >= normal + em / 4,
               "The rendered text leaves a distinct gap before symmetry: " + separated + " px versus " + normal + " px");
    }
    function test_magnetic_column_shows_none_and_aligns_each_choice() {
        const moments = group("atom_site_moment");
        const table = findChild(moments, "atomSiteMoments.list");
        verify(table !== null, "The moments group exposes its rendered table");
        const headers = Render.cells(table.headerItem);
        verify(headers.some(cell => cell.visible && String(cell.text) === "Ion"), "The moment choice column is headed Ion");
        const bounds = cell => [cell.mapToItem(moments, 0, 0).x, cell.mapToItem(moments, cell.width, 0).x];
        const labels = [];
        let firstColumn;
        for (let i = 0; i < table.count; ++i) {
            const box = findChild(revealMagneticRow(table, i), "atomSiteMoment.ion." + i);
            verify(box && box.visible && box.width > 0, "Each site has a laid-out magnetic combo box");
            labels.push(box.currentText);
            const [columnLeft, columnRight] = bounds(box.parent);
            firstColumn = firstColumn ?? [columnLeft, columnRight];
            const [boxLeft, boxRight] = bounds(box);
            verify(Math.abs(columnLeft - firstColumn[0]) <= 1 && Math.abs(columnRight - firstColumn[1]) <= 1,
                   "Each Ion choice occupies the same aligned table column");
            verify(boxLeft >= columnLeft - 1 && boxRight <= columnRight + 1,
                   "Each rendered ion selector fits within its aligned column");
        }
        compare(labels.length, 6, "Every cobalt, silicon and oxygen site has its own choice");
        compare(labels, ["Co2+", "Co2+", "none", "none", "none", "none"], "Nonmagnetic sites display none and the cobalt sites display their ion");
        const co = findChild(revealMagneticRow(table, 0), "atomSiteMoment.ion.0");
        verify(co !== null, "The first cobalt site keeps its selector when the table returns to it");
        const none = Array.from({length: co.count}, (_, i) => i).find(i => co.textAt(i) === "none");
        verify(none !== undefined, "A magnetic site offers none as an explicit choice");
        chooseCombo(co, none);
        tryVerify(() => {
            const box = findChild(table.itemAtIndex(0), "atomSiteMoment.ion.0");
            return box && box.currentText === "none";
        }, 3000, "Choosing none removes the cobalt moment from that site");
        const cleared = findChild(table.itemAtIndex(0), "atomSiteMoment.mx.0");
        verify(cleared && cleared.item === null, "Choosing none removes the site's moment parameter as well as its ion");
    }
    function test_moment_colour_preferences_offer_three_schemes() {
        function openAppearance() {
            Preferences.dialogTab = "appearance";
            click("appBar.button.preferences");
            const dialog = findChild(appWindow, "preferences");
            tryCompare(dialog, "opened", true, 2000, "The production Preferences dialog opens on Appearance");
            const tab = findChild(dialog.contentItem, "preferences.tab.appearance");
            tryCompare(tab, "checked", true, 2000, "The real Appearance tab is selected");
            return dialog;
        }
        const dialog = openAppearance();
        const items = Render.descendants(dialog.contentItem);
        verify(items.some(item => item.visible && /^Magnetic moment arrows:?$/.test(item.text || "")),
               "Appearance labels the selector Magnetic moment arrows");
        const box = findChild(dialog.contentItem, "preferences.momentColours");
        verify(box && box.visible, "Appearance exposes one named magnetic moment arrow selector");
        const labels = ["Atom colour", "Greyed atom colour", "Single grey"];
        const schemes = ["atom", "greyed", "single"];
        compare(Array.from({length: box.count}, (_, i) => box.textAt(i)), labels,
                "The arrow selector offers the three approved schemes");
        compare(box.currentText, labels[1], "Greyed atom colour is the default in a fresh preference store");
        for (const index of [0, 1, 2]) {
            chooseCombo(box, index);
            tryCompare(box, "currentText", labels[index], 1000, "The arrow selector reflects the chosen label");
            compare(Preferences.momentColours, schemes[index], "The selected scheme writes back to Preferences");
        }
        dialog.close();
        tryCompare(dialog, "visible", false, 2000, "Closing Preferences releases pointer input");
        click("appBar.tab.structure");
        const view = Review.find(Ui.page(appWindow), "structure.view");
        verify(view !== null, "The Single palette is available to the production structure viewer");
        const controller = view.controller;
        const wasDark = controller.dark;
        controller.dark = false;
        const light = controller.styleColor("moment");
        controller.dark = true;
        const dark = controller.styleColor("moment");
        controller.dark = wasDark;
        verify(light.a > 0 && dark.a > 0, "Single supplies a visible moment colour in both palettes");
        verify(light.r === light.g && light.g === light.b && dark.r === dark.g && dark.g === dark.b, "Single retains neutral grey in both palettes");
        verify(dark.r > light.r, "Single uses a lighter grey in the dark palette");
        openAppearance();
        chooseCombo(box, 1);
        tryCompare(Preferences, "momentColours", "greyed", 1000, "The selector restores the default scheme");
        dialog.close();
        tryCompare(dialog, "visible", false, 2000, "The restored Preferences dialog closes");
    }
    function test_form_factor_group_edits_and_fits_its_ion_coefficients() {
        Session.closeProject();
        const path = "structures/cosio.edi";
        const witness = Probe.readFile("tests/fixtures/magnetic_pnma/form-factor-ions.edi");
        verify(witness.length > 0 && SettingsProof.write(scratch, path, witness),
               "The scratch structure has two Ho sites, one Er site and a nonmagnetic oxygen");
        verify(Session.openProject(scratch), "The two-ion form-factor witness opens through the app");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The form-factor witness builds its Structure workflow");
        const factors = group("magnetic_form_factor", "structure", "extras");
        verify(factors.title.startsWith("Magnetic form factors"),
               "Structure Extra names the Magnetic form factors group");
        const table = Render.descendants(factors).find(item => item.visible && item.headerItem &&
            typeof item.itemAtIndex === "function");
        verify(table, "The group lays out its production ion table");
        compare(table.count, 2, "Repeated Ho shares one ion row, Er has one row and oxygen has none");

        const ions = {};
        for (let index = 0; index < table.count; ++index) {
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            tryVerify(() => table.itemAtIndex(index) !== null, 2000, "The ion row has been materialised");
            const row = table.itemAtIndex(index);
            const ion = Render.descendants(row).find(item =>
                item.visible && /^(Ho|Er)(3|³)(\+|⁺)$/.test(String(item.text)));
            verify(ion && (ion.readOnly === true || typeof ion.positionToRectangle !== "function"),
                   "The ion identity is displayed and read-only");
            ions[String(ion.text).slice(0, 2)] = index;
        }
        compare(Object.keys(ions).sort(), ["Er", "Ho"], "Each independently declared ion has one row");
        const rowIndex = ions.Ho;
        table.positionViewAtIndex(rowIndex, ListView.Contain);
        table.forceLayout();

        function row() { return table.itemAtIndex(rowIndex); }
        const combo = Render.descendants(row()).find(item => item.visible && typeof item.textAt === "function");
        verify(combo && combo.count === 3, "The Ho ion row offers three approximation choices");
        const entries = Array.from({length: combo.count}, (_, index) => combo.textAt(index));
        const j0 = entries.indexOf("Spin only: ⟨j₀⟩");
        const dipole = entries.indexOf("Dipole: ⟨j₀⟩ + C₂⟨j₂⟩");
        const beyond = entries.indexOf("Extended: ⟨j₀⟩ + C₂⟨j₂⟩ + C₄⟨j₄⟩ + C₆⟨j₆⟩");
        verify(Math.min(j0, dipole, beyond) >= 0,
               "The three choices use the approved names and subscripted sums");
        function press(control, button) {
            Ui.scrollIntoView(control);
            tryVerify(() => !Ui.moving(appWindow.contentItem) && Ui.exposed(control), 3000,
                      "The real form-factor input is exposed after its viewports settle");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem, 3000), "The form-factor target reaches a rendered frame");
            let delay = 0;
            for (let parent = control.parent; parent; parent = parent.parent)
                if (typeof parent.pressDelay === "number")
                    delay = Math.max(delay, parent.pressDelay + 1);
            const point = Ui.clickPoint(control);
            mouseClick(control, point.x, point.y, button ?? Qt.LeftButton, undefined, delay);
        }
        function select(index) {
            if (combo.currentIndex === index)
                return;
            Ui.scrollIntoView(combo);
            tryVerify(() => Ui.exposed(combo), 2000, "The approximation control is exposed");
            press(combo);
            tryCompare(combo.popup, "opened", true, 2000, "A real click opens the approximation choices");
            const list = combo.popup.contentItem;
            tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 2000,
                      "The named approximation can be clicked in the popup");
            press(list.itemAtIndex(index));
            tryCompare(combo, "currentIndex", index, 2000, "Choosing an approximation updates the ion row");
            // A press on the box while its list still fades out closes that list and opens none.
            tryCompare(combo.popup, "visible", false, 2000, "The list has gone before the next choice");
        }
        function editableCoefficients() {
            const result = new Map();
            for (const cell of Render.descendants(row())) {
                const name = String(cell.item?.name ?? cell.objectName ?? "");
                const order = name.match(/(?:j|c)([246])(?:_coefficient)?(?:[.\d]*$)/i);
                if (order && cell.item && cell.visible && cell.enabled && !cell.readOnly)
                    result.set(Number(order[1]), cell);
            }
            return result;
        }
        select(dipole);
        tryVerify(() => editableCoefficients().has(2), 3000, "The dipole row exposes its C2 editor");
        const c2 = editableCoefficients().get(2);
        tryCompare(c2.item, "value", .25, 3000, "The Ho coefficient reads its independently declared starting value");
        const tooltip = [c2.ToolTip.text, ...Render.descendants(c2).map(item => item.text)].join(" ");
        verify(/land[eé]/i.test(tooltip) && /\bg\s*[:=≈]\s*1[.,]6(?:0+)?(?![\d.])/i.test(tooltip),
               "The C2 tooltip gives the matching Landé g of 1.6 from 2/(1+0.25)");

        for (const [choice, title, expected] of [[j0, "Spin only", []], [dipole, "Dipole", [2]], [beyond, "Extended", [2, 4, 6]]]) {
            select(choice);
            tryCompare(combo, "displayText", title, 2000, "The table displays the approximation name alone");
            tryVerify(() => JSON.stringify([...editableCoefficients().keys()].sort()) === JSON.stringify(expected),
                      3000, "Only the coefficients of the selected approximation can be edited: " + entries[choice]);
        }
        tryCompare(combo.popup, "visible", false, 2000, "The approximation chooser fully closes before editing coefficients");
        appWindow.requestActivate();
        tryCompare(appWindow, "active", true, 2000, "The test window has keyboard ownership before editing coefficients");
        for (const order of [2, 4, 6]) {
            let cell = editableCoefficients().get(order);
            verify(cell?.item.fittable, "The active coefficient is fittable: C" + order);
            Ui.scrollIntoView(cell);
            tryVerify(() => Ui.exposed(cell), 2000, "The coefficient editor is reachable: C" + order);
            const popup = Ui.parameterPopup(test, cell);
            const editor = Ui.parameterValue(test, cell, popup);
            Ui.focusParameter(test, editor);
            editor.selectAll();
            keyClick(Qt.Key_1);
            keyClick(Qt.Key_Return);
            tryCompare(cell.item, "value", 1, 3000, "A real popup edit updates the model coefficient: C" + order);
            popup.close();
            tryCompare(popup, "visible", false, 2000, "The value popup closes before reopening it to set Free");
            const parameter = cell.item;
            tryVerify(() => {
                cell = editableCoefficients().get(order);
                return cell?.item === parameter && cell.item.value === 1 && Ui.exposed(cell);
            }, 2000, "The edited coefficient is exposed in the current ion row: C" + order);
            // ADR-0103 F2 opens the shared value and Free popup with a primary click.
            press(cell);
            const context = Ui.openedParameterPopup(test, cell);
            const fit = findChild(context.contentItem, cell.objectName + ".popup.free");
            verify(fit && fit.enabled && fit.visible, "The active coefficient has a usable Free control: C" + order);
            if (!cell.item.free)
                press(fit);
            tryCompare(cell.item, "free", true, 3000, "The Free control publishes the fitting state: C" + order);
            keyClick(Qt.Key_Escape);
            tryCompare(context, "visible", false, 2000,
                       "The coefficient context menu fully closes before editing the next column");
        }
    }
    function test_magnetic_selector_and_scale_use_one_editing_surface() {
        compare(Session.project.structureViewOptions.momentScale, 1, "Default moment length is one Angstrom per Bohr magneton");
        const dialog = preferences.createObject(appWindow.contentItem);
        verify(dialog !== null, "The magnetic preference check uses the production dialog");
        dialog.open();
        tryCompare(dialog, "visible", true, 1000, "Preferences opens before checking duplicate controls");
        const appearanceTab = findChild(dialog.contentItem, "preferences.tab.appearance");
        verify(appearanceTab !== null, "The production Appearance preference tab is present");
        mouseClick(appearanceTab);
        verify(waitForPolish(dialog.contentItem), "Preference controls complete their layout");
        const preferenceItems = Render.descendants(dialog.contentItem);
        verify(!preferenceItems.some(item => /moment.*(?:scale|length)|(?:scale|length).*moment/i.test(String(item.text || item.label || item.objectName || ""))), "The moment length preference is removed when project Appearance owns the field");
        dialog.close();
        dialog.destroy();
        const appearances = groups("structure", "settings").filter(item => item.objectName === "group.appearance" && Ui.inPane(Ui.target(item)));
        compare(appearances.length, 1, "Magnetic scale is edited in the single Appearance group under Structure Settings");
        appearances[0].collapsed = false;
        const atom = findChild(appearances[0], "structure.appearance.atomScale");
        const moment = findChild(appearances[0], "structure.appearance.momentScale");
        verify(atom && atom.visible && moment && moment.visible, "Appearance exposes both scale controls");
        compare([atom.parameter.shortPrettyName, moment.parameter.shortPrettyName], ["Atom scale", "Moment scale"],
                "The settings retain the Atom scale and Moment scale labels");
        clickSidebarControl(moment.objectName);
        verify(SettingsProof.type(moment, "1.125") && SettingsProof.key(moment, Qt.Key_Return),
               "Actual keyboard input commits the moment scale in Structure Appearance");
        tryCompare(Session.project.structureViewOptions, "momentScale", 1.125, 2000,
                   "The rendered moment scale field writes back to its project owner");
        bnsSelectors();
        Ui.saveProject(this, Session, "The selected appearance scale saves through the real project");
        Session.closeProject();
        verify(Session.openProject(scratch), "The saved magnetic appearance reopens");
        compare(Session.project.structureViewOptions.momentScale, 1.125, "Moment scale survives project save and reload");
    }
    function checkVisibilityViews(reference) {
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The Structure pages finish building");
        click("appBar.tab.structure");
        const view = Review.find(Ui.page(appWindow), "structure.view");
        verify(view !== null, "The magnetic case reaches the real structure view");
        tryVerify(() => view.current, 10000, "The magnetic scene is current before visibility edits");
        const controller = view.controller;
        const options = Session.project.structureViewOptions;
        controller.viewAnimationDuration = 0;
        options.momentView = "through_atom";
        const xyz = v => [v.x, v.y, v.z];
        const quaternion = q => [q.scalar, q.x, q.y, q.z];
        const projection = m => [m.m11, m.m22, m.m13, m.m23];
        function cameraState() {
            const camera = view.view3d ? view.view3d.camera : null;
            return [
                xyz(controller.cameraPosition), quaternion(controller.cameraRotation),
                controller.magnification, controller.projection,
                controller.projection === "perspective" ? projection(controller.cameraProjection) : [controller.orthographicMagnification],
                camera ? [xyz(camera.scenePosition), quaternion(camera.sceneRotation),
                          controller.projection === "perspective" ? projection(camera.projection) :
                              [camera.horizontalMagnification, camera.verticalMagnification]] : []
            ];
        }
        const toolbar = Review.find(Ui.page(appWindow), "structure.toolbar");
        function pressToolbar(control) {
            const name = "structure.toolbar." + control;
            // The toolbar lays its controls out again after a change of the view.
            tryVerify(() => Ui.control(Probe, appWindow, name) ||
                            toolbar?.overflow.some(item => item.objectName === name), 2000,
                      "The applicable structure control is either on the toolbar or in More: " + control);
            if (Ui.control(Probe, appWindow, name)) {
                click(name);
                return;
            }
            click("structure.toolbar.more");
            const menu = findChild(toolbar, "structure.toolbar.more.popup");
            tryCompare(menu, "opened", true, 2000, "The toolbar's More menu opens");
            const item = Ui.find(menu.contentItem, name + ".overflow");
            const point = Ui.clickPoint(item);
            verify(point !== null, "More exposes the original toolbar action: " + control);
            mouseClick(item, point.x, point.y);
            menu.close();
            tryCompare(menu, "visible", false, 2000, "The overflow toolbar releases pointer input");
        }
        function change(control, property, action = null) {
            const before = cameraState();
            const prior = options[property];
            const revision = controller.revision;
            if (action)
                action();
            else
                pressToolbar(control);
            tryVerify(() => options[property] !== prior && controller.revision > revision, 5000,
                      control + " input publishes changed visibility and scene");
            appWindow.update();
            verify(waitForRendering(view, 5000), control + " reaches a rendered frame with the new visibility");
            compare(cameraState(), before, reference.name + " " + control + " keeps camera position, orientation and zoom");
        }
        function samePoint(left, right) {
            return left.every((coordinate, axis) => Math.abs(coordinate - right[axis]) < 0.0001);
        }
        function verifySites(orbits, positions, context) {
            const hits = orbits.map(() => 0);
            for (const p of positions) {
                const index = orbits.findIndex(orbit => orbit.some(q => samePoint(p, q)));
                verify(index >= 0, context + " draws only reference coordinates: " + JSON.stringify(p));
                ++hits[index];
            }
            compare(hits, orbits.map(() => 1), context + " draws one instance per expected position or orbit");
        }
        let combo = null;
        tryVerify(() => {
            combo = Ui.control(Probe, appWindow, "structure.toolbar.atoms");
            return combo !== null && combo.count > 0;
        }, 5000, "The Atoms selector is exposed after the Structure toolbar settles");
        const entries = ["All", "Asymmetric unit (crystal)", "Asymmetric unit (magnetic)", "Magnetic atoms", "None"];
        // The scene can be current before the first viewport layout publishes its instances.
        tryVerify(() => view.current && controller.spheres.count > 0, 5000,
                  "The current All atoms scene publishes its first instance table");
        appWindow.update();
        verify(waitForRendering(view, 5000), "The All atoms scene reaches a rendered frame");
        const spheres = controller.spheres;
        verifySites(reference.all, Array.from({length: spheres.count}, (_, row) => xyz(spheres.instancePosition(row))),
                    reference.name + " default All atoms");
        Atoms.checkEntries(test, combo, entries);
        Atoms.checkSelected(test, combo, "All");
        function select(index) {
            const label = entries[index];
            if (combo.currentText !== label)
                change("atoms", "atoms", () => Atoms.select(test, Probe, appWindow, combo, label));
        }
        function verifyView(index, moments, atomOrbits, arrowOrbits) {
            select(index);
            if (moments !== options.showMoments)
                change("moments", "showMoments");
            const context = reference.name + " " + entries[index] + " moments " + (moments ? "on" : "off");
            const spheres = controller.spheres;
            const shafts = controller.triadShafts;
            const heads = controller.triadHeads;
            const centres = Array.from({length: spheres.count}, (_, row) => xyz(spheres.instancePosition(row)));
            verifySites(atomOrbits, centres, context + " atoms");
            compare(shafts.count, heads.count, context + " every arrow has a shaft and a head");
            const anchors = Array.from({length: shafts.count}, (_, row) => {
                // Recover the centre of the whole arrow from the two mesh centres and lengths.
                const shaft = xyz(shafts.instancePosition(row));
                const head = xyz(heads.instancePosition(row));
                const headLength = heads.instanceScale(row).y;
                const fraction = headLength / (shafts.instanceScale(row).y + headLength);
                return shaft.map((v, axis) => v + fraction * (head[axis] - v));
            });
            verifySites(arrowOrbits, anchors, context + " moments");
            if (atomOrbits.length)
                verify(anchors.every(anchor => centres.some(centre => samePoint(anchor, centre))),
                       context + " anchors every arrow on a displayed magnetic atom");
        }
        for (let mode = 0; mode < 2; ++mode) {
            if (mode === 1) {
                const beforeProjection = controller.projection;
                pressToolbar("projection");
                tryVerify(() => controller.projection !== beforeProjection, 5000, "Both projections are exercised");
            }
            const beforeZoom = controller.magnification;
            controller.zoomAt(view.width * 0.42, view.height * 0.58, 120);
            tryVerify(() => controller.magnification !== beforeZoom, 5000, "Visibility starts from an adjusted zoom");
            appWindow.update();
            verify(waitForRendering(view, 5000), "The adjusted camera reaches a rendered frame");
            const [position, orientation, zoom] = cameraState();
            verify(position.concat(orientation, zoom).every(Number.isFinite),
                   "The camera contains finite position, orientation and zoom");
            if (options.axes)
                change("axes", "axes");
            for (const args of [
                [0, false, reference.all, []], [1, false, reference.crystal, []],
                [2, false, reference.magnetic, []], [0, true, reference.all, reference.cobalt],
                [3, true, reference.cobalt, reference.cobalt], [4, true, [], reference.cobalt],
                [1, true, reference.crystal, reference.crystalCobalt],
                [2, true, reference.magnetic, reference.magneticCobalt], [4, true, [], reference.cobalt]
            ])
                verifyView(...args);
            for (const [control, property] of [["bonds", "bonds"], ["labels", "showLabels"],
                                               ["moments", "showMoments"], ["cell", "cell"], ["axes", "axes"]]) {
                if (control === "bonds" && reference.name === "Doubled parent cell" &&
                    !Ui.control(Probe, appWindow, "structure.toolbar.bonds") &&
                    !toolbar?.overflow.some(item => item.objectName === "structure.toolbar.bonds"))
                    continue;
                const original = options[property];
                change(control, property);
                change(control, property);
                compare(options[property], original, control + " is tested both hidden and shown");
            }
        }
    }
    function test_visibility_keeps_camera_and_independent_moments_data() {
        return [{tag: "pnma", doubled: false}, {tag: "doubled", doubled: true}];
    }
    function test_visibility_keeps_camera_and_independent_moments(data) {
        const flatten = lists => [].concat(...lists);
        const singletons = points => points.map(point => [point]);
        if (!data.doubled) {
            // ISODISTORT Pnma.1 operations and the published 2.344 K sites.
            const operations = [
                ([x,y,z]) => [x,y,z], ([x,y,z]) => [x+0.5,-y+0.5,-z+0.5],
                ([x,y,z]) => [-x,y+0.5,-z], ([x,y,z]) => [-x+0.5,-y,z+0.5],
                ([x,y,z]) => [-x,-y,-z], ([x,y,z]) => [-x+0.5,y+0.5,z+0.5],
                ([x,y,z]) => [x,-y+0.5,z], ([x,y,z]) => [x+0.5,y,-z+0.5]
            ];
            const sites = [[0,0,0], [0.2809,0.25,0.9836], [0.0933,0.25,0.4278],
                           [0.0896,0.25,0.773], [0.4478,0.25,0.2179], [0.1639,0.0321,0.2805]];
            const periodic = sites.map(site => [...new Set(operations.map(op =>
                op(site).map(x => (x - Math.floor(x)).toFixed(6)).join(",")))].map(key => key.split(",").map(Number)));
            compare(periodic.map(orbit => orbit.length), [4,4,4,4,4,8],
                    "Independent Pnma and Pnma.1 operations give the published Wyckoff multiplicities");
            // A closed cell includes the adjacent image on each face of a boundary site.
            const images = x => x === 0 ? [0, 1] : [x];
            const display = periodic.map(orbit => {
                const points = [];
                for (const [x, y, z] of orbit)
                    for (const a of images(x))
                        for (const b of images(y))
                            for (const c of images(z))
                                points.push([a*10.308064, b*6.002187, c*4.787394]);
                return points;
            });
            checkVisibilityViews({
                name: "2.344 K cobalt olivine", all: singletons(flatten(display)),
                crystal: display, magnetic: display, cobalt: singletons(flatten(display.slice(0, 2))),
                crystalCobalt: display.slice(0, 2), magneticCobalt: display.slice(0, 2)
            });
            return;
        }

        Session.closeProject();
        const file = Probe.readFile("tests/fixtures/magnetic_pnma/doubled-atom-orbits.edi");
        verify(file.length > 0 && SettingsProof.write(scratch, "structures/cosio.edi", file),
               "The scratch project carries the doubled parent-cell witness");
        verify(Session.openProject(scratch), "The doubled parent-cell project opens");
        // The P1 child's magnetic identity leaves each site alone. Parent translation
        // (1/2,0,0) in the child basis pairs the two Co and two O sites.
        const positions = [[1,1.5,3], [5,1.5,3], [2,3,6], [6,3,6]];
        const magnetic = singletons(positions);
        checkVisibilityViews({
            name: "Doubled parent cell", all: magnetic, magnetic: magnetic,
            crystal: [positions.slice(0, 2), positions.slice(2)], cobalt: magnetic.slice(0, 2),
            crystalCobalt: [positions.slice(0, 2)], magneticCobalt: magnetic.slice(0, 2)
        });
        for (const label of ["Asymmetric unit (crystal)", "Asymmetric unit (magnetic)", "Magnetic atoms", "None", "All"]) {
            const combo = Ui.control(Probe, appWindow, "structure.toolbar.atoms");
            Atoms.select(test, Probe, appWindow, combo, label);
            const selected = Session.project.structureViewOptions.atoms;
            Ui.saveProject(this, Session, "The project saves with the selected Atoms view");
            Session.closeProject();
            verify(Session.openProject(scratch), "The saved Atoms view reopens from disk");
            tryCompare(Session.project.structureViewOptions, "atoms", selected, 2000,
                       "The selected appearance value survives save and reload");
            tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 10000,
                      "The saved Structure pages rebuild before reading the Atoms selector");
            click("appBar.tab.structure");
            tryVerify(() => Review.find(Ui.page(appWindow), "structure.view")?.current, 15000,
                      "The reopened structure publishes current geometry");
            let reopened = null;
            tryVerify(() => {
                reopened = Ui.control(Probe, appWindow, "structure.toolbar.atoms");
                return reopened !== null && reopened.count > 0;
            }, 5000, "The reopened Structure toolbar exposes its Atoms selector");
            tryCompare(reopened, "currentText", label, 2000, "The toolbar restores the selected view after reload");
            Atoms.checkSelected(test, reopened, label);
        }
    }
    function test_analysis_contains_only_independent_magnetic_components() {
        click("appBar.tab.analysis");
        const rows = Probe.rows(Session.project.parameters).filter(row => row.category === "atom_site_moment");
        compare(rows.length, 6, "Analysis exposes the six components of the two magnetic sites");
        compare(rows.filter(row => row.fittable).length, 4, "Analysis allows exactly four symmetry-independent cobalt components");
        const filters = Probe.objectsWithProperty(Ui.page(appWindow), "categoryGroups");
        verify(filters.some(filter => filter.categoryGroups.some(row => row.key === "atom_site_moment" && /Magnetic moments/.test(row.title))), "The Analysis category uses the readable Magnetic moments title");
    }
    function tickRows(chart) {
        return PatternProof.series(chart, "chart.series.bragg.").filter(row =>
            row.points.some(point => Number.isFinite(point.y)));
    }
    function tickLabels(chart) {
        return Render.descendants(chart).filter(item =>
            item.objectName === "chart.bragg.label" && item.visible);
    }
    function tickRowFor(rows, label) {
        return rows.find(row => Math.abs(label.modelData.centre - row.points[0].y) < .5);
    }
    function test_nuclear_and_magnetic_tick_rows_cover_the_independent_reflections() {
        openCobaltProject("pd-neut-cwl_cosio-d20_2k", true);
        const chart = pattern.createObject(appWindow.contentItem, {experiment: Session.project.currentExperiment});
        verify(chart !== null && waitForPolish(chart), "The magnetic chart reaches the actual shared controller");
        const controller = Probe.objectsWithProperty(chart, "braggLabels")[0];
        verify(controller, "The pattern exposes its presentation controller");
        tryCompare(controller, "braggRows", 2, 5000, "A magnetic phase has separate nuclear and magnetic tick rows");
        appWindow.update();
        verify(waitForRendering(chart, 5000), "The chart renders after the tick rows are published");
        tryVerify(() => tickRows(chart).length === 2 && tickLabels(chart).length === 2,
                  5000, "Both tick series and their labels are populated");
        const rows = tickRows(chart);
        const labels = tickLabels(chart);
        const magneticLabel = labels.find(item => item.segments.some(part => part.icon === "ed:magnetic-form-factors"));
        const nuclearLabel = labels.find(item => item.segments.some(part => part.icon === "ed:structure"));
        verify(magneticLabel && nuclearLabel, "Each tick series has its own visible structure or magnet icon");
        const magnetic = tickRowFor(rows, magneticLabel);
        const nuclear = tickRowFor(rows, nuclearLabel);
        verify(magnetic && nuclear && magnetic !== nuclear, "Each label identifies a distinct populated tick row");
        verify(String(magnetic.color) !== String(nuclear.color), "The two tick series retain their distinct fill colours");

        const expected = JSON.parse(SettingsProof.text(Probe.repoUrl("tests/fixtures/magnetic_pnma"), "magnetic-ticks.json"));
        const left = controller.xMin;
        const right = controller.xMax;
        const columns = Math.floor(controller.plotWidth * controller.devicePixelRatio);
        verify(columns > 0 && right > left, "The rendered pattern has a nonempty pixel grid");
        const column = x => Math.min(columns - 1, Math.floor((x - left) / (right - left) * columns));
        const occupied = new Map();
        for (const [row, label] of [[magnetic, magneticLabel], [nuclear, nuclearLabel]]) {
            const ticks = [];
            for (const point of row.points) {
                if (Number.isFinite(point.x) && point.y < label.modelData.centre)
                    ticks.push(column(point.x));
            }
            occupied.set(row, new Set(ticks));
            compare(occupied.get(row).size, ticks.length, "A row draws at most one tick per pixel column");
        }
        const eligible = angle => left <= angle && angle <= right &&
            !expected.excluded.some(([lo, hi]) => lo <= angle && angle <= hi);
        const visible = expected.reflections.filter(({angle}) => eligible(angle));
        for (const hkl of ["1,0,0", "0,0,1"])
            verify(visible.some(peak => String(peak.hkl) === hkl), "The view includes the nuclear-forbidden control " + hkl);
        verify(new Set(visible.map(({angle}) => column(angle))).size < visible.length,
               "Independent reflections exercise at least one shared pixel column");
        const missing = visible.filter(({angle}) => !occupied.get(magnetic).has(column(angle)));
        compare(missing.length, 0, "Every visible independent magnetic reflection has a tick in its column: " +
                missing.map(({hkl, angle}) => "(" + hkl + ") at " + angle).join(", "));
        for (const [row, isMagnetic] of [[magnetic, true], [nuclear, false]]) {
            const input = PatternProof.braggInputs(Session.project.currentExperiment, isMagnetic).filter(eligible);
            verify(input.length > 0, "The crystallography engine supplies unbinned reflections for each tick row");
            const expectedColumns = new Set(input.map(column));
            const actualColumns = occupied.get(row);
            const missingColumns = [...expectedColumns].filter(index => !actualColumns.has(index));
            compare(missingColumns.length, 0,
                    "Every eligible " + (isMagnetic ? "magnetic" : "nuclear") + " input reflection is represented in its row");
        }
        for (const label of [magneticLabel, nuclearLabel]) {
            compare(label.segments.length, 1, "ADR-0084 draws only the identifying icon beside each tick row");
            verify(label.segments[0].text === undefined, "The icon itself carries no inline phase name");
            mouseMove(label, label.width / 2, label.height / 2);
            tryVerify(() => SettingsProof.tooltipObjects(label)
                .some(tip => tip.visible && tip.text === "cosio"),
                3000, "Hovering each tick icon shows the same phase name without a suffix");
        }
        const magnet = magneticLabel.segments.find(part => part.icon === "ed:magnetic-form-factors");
        const structure = nuclearLabel.segments.find(part => part.icon === "ed:structure");
        compare(String(magnet.color), String(magnetic.color), "The magnet icon matches its own magnetic tick shade");
        compare(String(structure.color), String(nuclear.color), "The structure icon matches its own nuclear tick shade");
        chart.destroy();
        checkMagneticTicksWithDisabledAlternates();
    }
    function checkMagneticTicksWithDisabledAlternates() {
        const root = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_2k"));
        const frozen = Probe.readFile("tests/fixtures/magnetic_pnma/cosio-2k-reference.edi");
        const alternates = ["alt_a", "alt_b", "alt_c", "alt_d"];
        const activeLengths = {"cosio": 10.30806, "zz_magnetic": 12.6};
        const names = [...alternates, ...Object.keys(activeLengths)];
        for (const name of names) {
            const length = activeLengths[name] ?? 9.25;
            const content = frozen.replace(/^data_cosio/m, "data_" + name)
                                  .replace(/^_cell\.length_a .+$/m, "_cell.length_a " + length);
            verify(SettingsProof.write(root, "structures/" + name + ".edi", content), "The independent magnetic input supplies " + name);
        }
        const patternPath = "experiments/d20.edi";
        const original = SettingsProof.text(root, patternPath);
        const inputLinks = /^_linked_structure\.scale\ncosio .+$/m;
        verify(inputLinks.test(original), "The documented bank initially has a single named link");
        const records = names.map(name => name + " 1 " + (activeLengths[name] !== undefined ? "true" : "false"));
        const updated = original.replace(inputLinks, "_linked_structure.scale\n_linked_structure.enabled\n" + records.join("\n"));
        verify(SettingsProof.write(root, patternPath, updated), "The bank names two active phases and four disabled alternates");
        Session.closeProject();
        verify(Session.openProject(root), "The mixed magnetic bank opens normally");
        tryCompare(Session.project, "calculating", false, 15000, "The mixed magnetic bank finishes its input calculation");
        const bank = Session.project.currentExperiment;
        const links = Probe.rows(bank.linkedStructures);
        compare(links.filter(link => !link.enabled).map(link => link.structureId).sort(), alternates, "All four disabled magnetic alternatives occupy project positions");
        compare(links.filter(link => link.enabled).map(link => link.structureId).sort(), Object.keys(activeLengths), "The experiment has both intended enabled magnetic phases");

        Preferences.structureCurves = true;
        Preferences.patternLegendShown = true;
        const chart = pattern.createObject(appWindow.contentItem, {
            experiment: bank,
            settingsPage: "pattern",
            colors: createTemporaryObject(lightFigure, appWindow)
        });
        verify(chart && waitForPolish(chart), "The mixed bank uses the real pattern chart");
        const controller = Probe.objectsWithProperty(chart, "braggLabels")[0];
        verify(controller, "The mixed bank has a real tick controller");
        const phase = label => label.modelData.text;
        function checkVisible(expected) {
            appWindow.update();
            verify(waitForRendering(chart, 5000), "A rendered frame publishes the bank's current tick rows");
            tryVerify(() => tickLabels(chart).length === 2 * expected.length && tickRows(chart).length === 2 * expected.length, 5000,
                      "Every enabled phase draws two populated tick rows and labels");
            const labels = tickLabels(chart), rows = tickRows(chart);
            const legend = findChild(chart, "chart.legend");
            verify(legend && legend.visible, "The same chart exposes its live contribution legend");
            const entries = Render.descendants(legend).filter(item => item.objectName === "chart.legend.entry" && item.visible && item.bragg);
            const areas = Render.series(chart).filter(area => /^chart\.series\.structure\.\d+$/.test(area.objectName) &&
                area.outline.count > 0 && area.upperSeries.count > 0 && area.lowerSeries.count > 0 &&
                area.outline.color.a > 0 && area.color.a > 0);
            compare(areas.length, 2 * expected.length, "Both visible contributions of every enabled phase have populated curves and fills");
            for (const icon of ["ed:structure", "ed:magnetic-form-factors"]) {
                const matching = labels.filter(label => label.segments.some(part => part.icon === icon));
                compare(matching.map(phase).sort(), expected, "Only the enabled phases have the expected " + icon + " tick label");
            }
            const columns = Math.floor(controller.plotWidth * controller.devicePixelRatio);
            verify(columns > 1, "The chart has distinct rendered pixel columns");
            const width = controller.xMax - controller.xMin;
            const column = angle => Math.floor((angle - controller.xMin) * columns / width);
            const seen = new Set();
            for (const name of expected) {
                const label = labels.find(item => phase(item) === name && item.segments.some(part => part.icon === "ed:magnetic-form-factors"));
                const row = tickRowFor(rows, label);
                verify(row && !seen.has(row), "The magnetic label resolves to a distinct nonempty rendered series for " + name);
                seen.add(row);
                // The independent Pnma 100 satellite uses d=a and the documented D20 wavelength and zero.
                const angle = 360 / Math.PI * Math.asin(1.87 / (2 * activeLengths[name])) + .29433;
                verify(controller.xMin < angle && angle < controller.xMax, "The independently placed 100 satellite is on screen for " + name);
                verify(row.points.some(point => Number.isFinite(point.x) && point.y < label.modelData.centre &&
                    Math.abs(column(point.x) - column(angle)) <= 1), "The actual magnetic row draws its own independently positioned 100 satellite for " + name);
                for (const glyph of ["ed:structure", "ed:magnetic-form-factors"]) {
                    const tickLabel = labels.find(item => phase(item) === name && item.segments.some(part => part.icon === glyph));
                    const tick = tickRowFor(rows, tickLabel);
                    const entry = entries.find(item => item.segments.some(part => part.text === name) &&
                        item.segments.some(part => part.icon === glyph));
                    const available = entries.map(item => item.named + " " + item.mark).join(", ");
                    verify(entry, "The " + glyph + " legend identifies " + name + " among " + available);
                    verify(tick, "The " + glyph + " label identifies its populated tick for " + name);
                    const shade = String(tick.color);
                    compare(String(entry.segments.find(part => part.icon === glyph).color), shade, "The legend icon and tick share the same shade for " + name);
                    verify(areas.some(area => String(area.outline.color) === shade), "The legend shade identifies a populated contribution curve for " + name);
                }
            }
            return labels.filter(item => item.segments.some(part => part.icon === "ed:magnetic-form-factors")).map(item => String(item.segments.find(part => part.icon === "ed:magnetic-form-factors").color));
        }
        const both = Object.keys(activeLengths);
        priorChartPalette = Preferences.colourScheme;
        Preferences.colourScheme = "main";
        const main = checkVisible(both);
        Preferences.colourScheme = "colourBlindSafe";
        const accessible = checkVisible(both);
        verify(main.some((shade, i) => shade !== accessible[i]), "Changing palette recolours the rendered magnetic rows");
        const last = links.findIndex(link => link.structureId === "zz_magnetic");
        verify(last >= 0 && bank.linkedStructures.setEnabled(last, false), "A real link edit disables the second magnetic phase");
        tryCompare(Session.project, "calculating", false, 10000, "The reduced enabled set publishes its calculation");
        checkVisible(["cosio"]);
        verify(bank.linkedStructures.setEnabled(last, true), "Re-enabling the later magnetic phase grows the same chart again");
        tryCompare(Session.project, "calculating", false, 10000, "The restored enabled set publishes its calculation");
        checkVisible(both);
        chart.destroy();
    }
    function test_magnetic_extraction_draws_one_complete_tick_row_data() {
        return [{tag: "le-bail", token: "le_bail"}, {tag: "pawley", token: "pawley"}];
    }
    function test_magnetic_extraction_draws_one_complete_tick_row(data) {
        const example = "pd-neut-cwl_cosio-d20_2k";
        const project = SettingsProof.copyProject(ExampleRoots.fixedUrl(example + "/project"));
        const reference = Probe.readFile("tests/fixtures/magnetic_pnma/cosio-2k-reference.edi");
        verify(reference.length > 0 && SettingsProof.write(project, "structures/cosio.edi", reference + "\n_structure.calc_method " + data.token + "\n"),
               "The extraction test preserves the fixed geometry of the independently enumerated reflections");
        verify(Session.openProject(project), "The app opens the measured magnetic structure under the requested method");
        tryCompare(Session.project, "calculating", false, 15000, "The magnetic reflection calculation finishes");
        const frozen = JSON.parse(Probe.readFile("tests/fixtures/magnetic_pnma/reflection-table.json"))[example];
        compare(frozen.length, 237, "The fixed CoSiO reference contains 237 indexed reflections");
        tryCompare(experimentReflectionTable(), "count", frozen.length, 5000, "The extracted reflection table retains all 237 magnetic rows");
        const chart = pattern.createObject(appWindow.contentItem, {experiment: Session.project.currentExperiment});
        verify(chart !== null && waitForPolish(chart), "The actual pattern chart lays out its tick viewport");
        const controller = Probe.objectsWithProperty(chart, "braggLabels")[0];
        verify(controller, "The chart exposes its live tick presentation");
        controller.viewRanges = [6, 155, NaN, NaN];
        tryCompare(controller, "braggRows", 1, 5000, "A magnetic Le Bail or Pawley pattern has exactly one tick row");
        tryVerify(() => tickRows(chart).length === 1 && tickLabels(chart).length === 1, 5000, "Exactly one tick series and its visible label are populated");
        const source = PatternProof.braggOrbits(Session.project);
        compare(source.length, 1, "The unbinned tick presentation has exactly one magnetic extraction row");
        compare(Array.from(source[0]).sort(), frozen.map(reflection => reflection[0]).sort(),
                "The one unbinned tick row covers every Miller index in the independent 237-row reference");
        const row = tickRows(chart)[0];
        const label = tickLabels(chart)[0];
        const x = row.points.filter(point => Number.isFinite(point.x) && point.y < label.modelData.centre).map(point => point.x);
        const angles = frozen.map(reflection => reflection[2]);
        verify(controller.xMin < Math.min(...angles) && controller.xMax > Math.max(...angles), "The viewport includes the complete independent reflection list");
        const excluded = JSON.parse(Probe.readFile("tests/fixtures/magnetic_pnma/magnetic-ticks.json")).excluded;
        const visible = angles.filter(angle => !excluded.some(([lo, hi]) => lo <= angle && angle <= hi));
        const pixel = (controller.xMax - controller.xMin) / Math.floor(controller.plotWidth * controller.devicePixelRatio);
        verify(Number.isFinite(pixel) && pixel > 0, "The chart draws a finite physical pixel grid");
        const missing = visible.filter(angle => !x.some(at => Math.abs(at - angle) <= pixel + 0.00051));
        compare(missing, [], "Every unmasked reflection has a tick in the single painted row within its drawing and source precision");
        chart.destroy();
    }
    function test_phase_contributions_draw_two_independent_curves_and_fills() {
        openMagneticFitExample();
        priorChartPalette = Preferences.colourScheme;
        Preferences.colourScheme = "main";
        const reference = JSON.parse(SettingsProof.text(Probe.repoUrl("tests/fixtures/single_crystal_pattern"), "powder-colours.json"));
        const main = reference.palettes[reference.tokens.indexOf("main")];
        // ADR-0084, point 7: the structure's own colour draws its magnetic part, and the crystal part of one without a parent
        // takes the next colour of the palette.
        const [magneticShade, crystalShade] = main.light.slice(2, 4).map(shade => shade.toLowerCase());
        Preferences.structureCurves = true;
        Preferences.patternLegendShown = true;
        const chart = pattern.createObject(appWindow.contentItem, {
            experiment: Session.project.currentExperiment,
            settingsPage: "pattern",
            colors: createTemporaryObject(lightFigure, appWindow)
        });
        verify(chart && waitForPolish(chart), "The contribution check uses the production chart");
        const controller = Probe.objectsWithProperty(chart, "braggLabels")[0];
        verify(controller, "The pattern exposes its presentation controller");
        const areas = () => Render.series(chart).filter(series => /^chart\.series\.structure\.\d+$/.test(series.objectName));
        appWindow.update();
        verify(waitForRendering(chart, 5000), "The chart renders after the phase fills are published");
        tryVerify(() => areas().length === 2 && areas().every(area => area.upperSeries.count > 0 && area.lowerSeries.count > 0)
                  && tickRows(chart).length === 2, 5000, "One magnetic phase draws two populated contribution fills and tick rows");
        const [first, second] = areas();
        verify(controller.plotHeight > 0, "The contribution fills have a rendered plot height");
        const lift = .05 * (controller.yMax - controller.yMin) / controller.plotHeight;
        for (const area of [first, second]) {
            verify(area.outline.count > 0 && area.outline.color.a > 0 && area.color.a > 0, "Each contribution draws a populated visible outline and a visible fill");
            const edges = new Map();
            for (let i = 0; i < area.upperSeries.count; ++i) {
                const upper = area.upperSeries.at(i);
                const lower = area.lowerSeries.at(i);
                compare(upper.x, lower.x, "The two fill edges share the same horizontal sample");
                if (!edges.has(upper.x))
                    edges.set(upper.x, []);
                edges.get(upper.x).push({upper: upper.y, base: lower.y});
            }
            function closesAt(x) {
                const samples = edges.get(x) || [];
                verify(samples.length > 1 && samples.some(edge =>
                    Math.abs(edge.upper - edge.base - lift) < 1e-8),
                    "The fill closes onto its base beside the gap at " + x + "°");
            }
            let previous = null;
            let inGap = false;
            let internalGaps = 0;
            for (let i = 0; i < area.outline.count; ++i) {
                const point = area.outline.at(i);
                if (!Number.isFinite(point.y)) {
                    if (previous && !inGap) {
                        closesAt(previous.x);
                        inGap = true;
                    }
                    continue;
                }
                if (inGap) {
                    closesAt(point.x);
                    ++internalGaps;
                    inGap = false;
                }
                const matches = edges.get(point.x) || [];
                verify(matches.some(edge => Math.abs(edge.upper - Math.max(point.y, edge.base + lift)) < 1e-8),
                       "Each contribution fill follows its own curve at " + point.x + "°");
                previous = point;
            }
            verify(internalGaps > 0, "The example exercises an internal fill closure");
        }
        verify(String(first.outline.color) !== String(second.outline.color), "Nuclear and magnetic contributions use different shades");
        const legend = findChild(chart, "chart.legend");
        verify(legend && legend.visible, "The real chart legend exposes the two phase controls");
        const rows = Render.descendants(legend).filter(item => item.objectName === "chart.legend.entry" && item.visible && item.bragg && item.segments.some(part => part.text === "cosio"));
        compare(rows.length, 2, "The legend presents two independent controls for the same phase");
        const ticks = tickRows(chart);
        const labels = tickLabels(chart);
        const actualPalette = [];
        const rgb = colour => [colour.r, colour.g, colour.b];
        for (const glyph of ["ed:structure", "ed:magnetic-form-factors"]) {
            const label = labels.find(item => item.segments.some(part => part.icon === glyph));
            const entry = rows.find(item => item.segments.some(part => part.icon === glyph));
            verify(label && entry, "The contribution and its tick row share the approved icon: " + glyph);
            const tick = tickRowFor(ticks, label);
            verify(tick, "Each contribution icon identifies an actual populated tick series");
            compare(String(entry.segments.find(part => part.icon === glyph).color), String(tick.color),
                    "Each contribution control uses its tick row's shade");
            const area = areas().find(candidate => String(candidate.outline.color) === String(tick.color));
            verify(area, "Each contribution curve matches its tick shade");
            compare(rgb(area.color), rgb(tick.color), "The fill shares its contribution's colour with the tick and outline");
            actualPalette.push(String(tick.color).toLowerCase());
        }
        compare(actualPalette, [crystalShade, magneticShade], "The magnetic part takes its structure's own colour, and the crystal part the next one");
        const magneticControl = () => Render.descendants(legend).find(item => item.objectName === "chart.legend.entry" &&
            item.bragg && item.visible && item.segments.some(part => part.icon === "ed:magnetic-form-factors"));
        const nuclear = rows.find(item => item.segments.some(part => part.icon === "ed:structure"));
        const visibleShades = () => areas().filter(area => area.outline.color.a > 0 && area.color.a > 0 &&
            area.outline.count > 0 && area.upperSeries.count > 0 && area.lowerSeries.count > 0 &&
            Number.isFinite(area.outline.at(0).y) && Number.isFinite(area.upperSeries.at(0).y))
            .map(area => String(area.outline.color));
        function toggleMagnetic(hidden) {
            const row = magneticControl();
            verify(row && legend.toggleAt(row, row.width / 2, row.height / 2),
                   "The production legend accepts the magnetic row's click position");
            tryVerify(() => magneticControl()?.hidden === hidden, 2000,
                      "The magnetic legend entry publishes its changed visibility state");
        }
        const nuclearShade = String(nuclear.color);
        toggleMagnetic(true);
        tryVerify(() => String(visibleShades()) === nuclearShade, 2000, "The magnetic legend control leaves only the nuclear curve and fill visible");
        toggleMagnetic(false);
        tryVerify(() => visibleShades().length === 2, 2000, "The magnetic legend control restores its curve and fill");
        chart.destroy();
    }
    function openCobaltProject(example, fixedMoments = false) {
        const project = SettingsProof.copyProject(ExampleRoots.fixedUrl(example + "/project"));
        if (fixedMoments) {
            const frozen = Probe.readFile("tests/fixtures/magnetic_pnma/cosio-2k-reference.edi");
            verify(frozen.length > 0 && SettingsProof.write(project, "structures/cosio.edi", frozen),
                   "The fixed-parameter replay uses the structure that supplied its independent reference");
        }
        verify(Session.openProject(project), "The gate opens a disposable copy of the documented cobalt project");
        tryCompare(Session.project, "calculating", false, 15000, "The example's initial measured pattern finishes");
        return project;
    }
    function openMagneticFitExample() {
        return openCobaltProject("pd-neut-cwl_cosio-d20_2k");
    }
    function openMagneticReferenceExample() {
        const path = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_2k"));
        const original = SettingsProof.text(path, "structures/cosio.edi");
        verify(original.includes("Co Co2+ dipole 0()"), "The independent FullProf comparison starts from the declared dipole input before selecting its j0 variant");
        verify(SettingsProof.write(path, "structures/cosio.edi", original.replace("Co Co2+ dipole 0()", "Co Co2+ j0 0")), "The private reference copy uses FullProf's j0 form factor with C2 fixed");
        // The example's experiment is the comparison's input as the example now writes it; the manual comparison
        // runs without the automatic background estimate.
        const autoMode = "_background_estimate.mode auto\n";
        const pattern = SettingsProof.text(path, "experiments/d20.edi").replace(autoMode, "");
        const apertures = pattern.match(/^_instrument_profile\.asym_fcj_[sd]l .*$/gm);
        compare(apertures.length, 2, "The reference variant identifies both independently specified FCJ apertures");
        verify(SettingsProof.write(path, "experiments/d20.edi", pattern.replace(/^(_instrument_profile\.asym_fcj_[sd]l) .*$/gm, "$1 0.0619")), "The private reference copy holds both apertures at FullProf's declared 0.0619");
        verify(Session.openProject(path), "The actual app loads the independent fixed-model FullProf variant");
        tryCompare(Session.project, "calculating", false, 10000, "The fixed-model reference is ready before fitting");
    }
    function experimentReflectionTable() {
        tryVerify(() => appWindow.pagesWanted > 0 && appWindow.pagesBuilt === appWindow.pagesWanted,
                  10000, "The new project's workflow pages finish rebuilding before navigation");
        Ui.click(test, Probe, appWindow, "appBar.tab.experiment", true);
        Ui.click(test, Probe, appWindow, "sideBar.tab.info", true);
        let reflections = null;
        tryVerify(() => {
            reflections = Review.findGroup(Ui.page(appWindow), "group.refln");
            return reflections !== null;
        }, 5000, "Experiment Info exposes the powder Reflections group");
        reflections.collapsed = false;
        Ui.scrollIntoView(reflections);
        let table = null;
        tryVerify(() => {
            table = findChild(reflections, "reflections.list");
            return table !== null && table.headerItem !== null;
        }, 5000, "The powder reflection table is rendered in Experiment Info");
        return table;
    }
    function test_experiment_reflections_match_crysta_data() {
        return [
            {tag: "magnetic", example: "pd-neut-cwl_cosio-d20_2k", magnetic: true},
            {tag: "nuclear", example: "pd-neut-cwl_cosio-d20", magnetic: false}
        ];
    }
    function test_experiment_reflections_match_crysta(data) {
        const project = openCobaltProject(data.example, data.magnetic);
        const text = SettingsProof.text(Probe.repoUrl("tests/fixtures/magnetic_pnma"), "reflection-table.json");
        const expected = new Map(JSON.parse(text)[data.example].map(([hkl, ...values]) => [hkl, values]));
        if (data.magnetic) {
            // crysta's one table of CODATA constants updated the scattering constant. The 26.20
            // wheel pins the live table before the writer rounds its model inputs.
            const fixture = Qt.resolvedUrl("../../fixtures/magnetic_pnma");
            const codata = JSON.parse(SettingsProof.text(fixture, "magnetic-reflection-table-codata.json"));
            for (const [file, hash] of Object.entries(codata.input_sha256))
                compare(SettingsProof.fileFacts(project, file).sha256, hash,
                        "The calculation uses the independently pinned reflection input: " + file);
            const live = new Map(codata.reflections.map(([hkl, ...values]) => [hkl, values]));
            compare(live.size, codata.reflections.length, "Each CODATA reflection has one independent row");
            compare([...live.keys()].sort(), [...expected.keys()].sort(),
                    "The live reference retains every original reflection");
            for (const [hkl, values] of live) {
                compare(values.length, expected.get(hkl).length, "The live row retains all reference columns for " + hkl);
                expected.set(hkl, values);
            }
        }
        const table = experimentReflectionTable();
        const cells = row => Array.from(row.contentRowData).filter(cell => typeof cell.text === "string" && cell.visible);
        const titles = ["", "h k l", "d (Å)", "2θ (deg)", "F² calc"];
        if (data.magnetic) {
            titles.push("|F<sub>M⊥</sub>|² calc");
            titles.push(Session.label("refln.f_squared_total_calc"));
        }
        compare(cells(table.headerItem).map(cell => cell.text), titles,
                "Experiment Info labels the powder reflection columns with their crystallographic quantities and units");
        tryCompare(table, "count", expected.size, 5000, "The table lists all reflections in crysta's independent loop");
        if (data.magnetic) {
            for (const hkl of ["1 0 0", "0 0 1"]) {
                const reference = expected.get(hkl);
                verify(reference && reference[2] === 0 && reference[3] > 0,
                       "The crysta loop includes the nuclear-forbidden magnetic reflection " + hkl);
            }
        }
        const seen = new Set();
        for (let i = 0; i < table.count; ++i) {
            table.positionViewAtIndex(i, ListView.Contain);
            table.forceLayout();
            tryVerify(() => Ui.rendered(table.itemAtIndex(i)), 1000, "Each reflection row is reachable after scrolling to row " + (i + 1));
            const row = cells(table.itemAtIndex(i));
            compare(row.length, titles.length, "The rendered reflection matches the column layout");
            const hkl = row[1].text.trim().replace(/\s+/g, " ");
            const reference = expected.get(hkl);
            verify(reference && !seen.has(hkl), "Each rendered reflection matches one unique crysta row: " + hkl);
            seen.add(hkl);
            for (let column = 0; column < reference.length; ++column) {
                const cell = row[column + 2];
                const full = Number(cell.full);
                const value = reference[column];
                const tolerance = Math.abs(value) * 5.01e-6 + 1e-12;
                verify(typeof cell.full === "string" && cell.full !== "" && Math.abs(full - value) <= tolerance,
                       "The " + titles[column + 2] + " cell matches the six-significant-digit reference for " +
                       hkl + ": displayed " + cell.full + ", reference " + value);
                if (column === 3) {
                    if (full !== 0 && (Math.abs(full) < .001 || Math.abs(full) >= 1000)) {
                        compare(cell.number, Ui.threeDigitDisplay(full),
                                "ADR-0017 preserves three significant digits for the outlying magnetic factor at " + hkl);
                    } else {
                        compare(cell.number, Ui.threeDecimals(full),
                                "The magnetic squared factor has up to three decimals and no zeros at the end for " + hkl);
                    }
                }
            }
            if (data.magnetic) {
                const [nuclear, magnetic, total] = row.slice(4).map(cell => Number(cell.full));
                verify(total === nuclear + magnetic,
                       "The calculated row displays the total beside its two factors for " + hkl);
            }
        }
    }
    function test_reflection_table_reads_the_stored_total() {
        const project = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_2k"));
        const file = "experiments/d20.edi";
        const original = SettingsProof.text(project, file);
        const data = original.indexOf("loop_\n_data.two_theta");
        verify(data > 0, "The published example supplies the measured loop boundary");
        // A calculation-only bank keeps the file's carried reflection rows in the table.
        // The independent sentinel differs from F² + |F_M⊥|² so a GUI sum fails this check.
        const input = original.slice(0, data) + [
            "_data_range.two_theta_min 10",
            "_data_range.two_theta_max 30",
            "_data_range.two_theta_step 0.5",
            "",
            "loop_",
            "_refln.id",
            "_refln.structure_id",
            "_refln.d_spacing",
            "_refln.sin_theta_over_lambda",
            "_refln.index_h",
            "_refln.index_k",
            "_refln.index_l",
            "_refln.f_calc",
            "_refln.f_squared_calc",
            "_refln.f_m_perp_squared_calc",
            "_refln.f_squared_total_calc",
            "_refln.two_theta",
            "1 cosio 4.78739 0.104441 0 0 1 0 0 29.25 42.125 22.8194",
            ""
        ].join("\n");
        verify(SettingsProof.write(project, file, input) && Session.openProject(project),
               "The app opens the isolated project with an explicitly stored total");
        const table = experimentReflectionTable();
        const headers = Array.from(table.headerItem.contentRowData).filter(cell => typeof cell.text === "string" && cell.visible);
        const index = headers.findIndex(cell => cell.uid === "refln.f_squared_total_calc");
        verify(index > 0 && headers[index - 1].uid === "refln.f_m_perp_squared_calc",
               "The dictionary's total column follows the magnetic factor in Experiment Extra");
        compare(headers[index].text, Session.label("refln.f_squared_total_calc"),
                "The total column shows its dictionary title");
        tryCompare(table, "count", 1, 5000, "The table exposes the one carried reflection");
        tryVerify(() => table.itemAtIndex(0) !== null, 5000, "The stored reflection has its rendered delegate");
        const cells = Array.from(table.itemAtIndex(0).contentRowData).filter(cell => typeof cell.text === "string" && cell.visible);
        compare(cells[1].text.trim(), "0 0 1", "The table reads the carried nuclear-forbidden reflection");
        compare(Number(cells[index].full), 42.125, "The rendered total comes from the saved cell");
        compare(cells[index].number, "42.125", "The total uses the dictionary's three-decimal style");
    }
    function test_fitted_experiment_saves_magnetic_squared_factors() {
        const project = openMagneticFitExample();
        const factor = "_refln.f_m_perp_squared_calc";
        verify(!SettingsProof.text(project, "experiments/d20.edi").includes(factor),
               "The input experiment has no previously saved magnetic reflection loop");
        const fit = Session.project.fit;
        verify(fit.available, "The published 2.3 K example admits its fit");
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 55000, "The app publishes the completed 2.3 K fit");
        compare(fit.outcome, "success", "The 2.3 K fit succeeds before saving its experiment");
        // The end of the fit is still being published for a moment, and a save is refused until then (ADR-0069).
        tryVerify(() => Session.save() || Session.lastError === "", 5000,
                  "A save is taken once the end of the fit is published");
        Ui.saveProject(this, Session, "The app saves the fitted project into its disposable directory");
        const lines = SettingsProof.text(project, "experiments/d20.edi").trim().split(/\r?\n/);
        const first = lines.findIndex(line => line.trim() === "_refln.id");
        verify(first >= 0, "The post-fit experiment file contains a calculated reflection loop");
        const headings = [];
        while (lines[first + headings.length]?.trim().startsWith("_refln."))
            headings.push(lines[first + headings.length].trim());
        const magnetic = headings.indexOf(factor);
        verify(magnetic >= 0, "The post-fit experiment reflection loop saves the magnetic squared factor item");
        const indices = ["h", "k", "l"].map(axis => headings.indexOf("_refln.index_" + axis));
        const nuclear = headings.indexOf("_refln.f_squared_calc");
        verify(indices.every(index => index >= 0) && nuclear >= 0, "The saved magnetic factors retain their reflection identities and nuclear factors");
        const rows = new Map();
        for (const line of lines.slice(first + headings.length)) {
            const values = line.trim().split(/\s+/);
            if (values.length !== headings.length || !/^\d+$/.test(values[0]))
                break;
            rows.set(indices.map(index => values[index]).join(" "), values);
        }
        for (const hkl of ["1 0 0", "0 0 1"]) {
            const row = rows.get(hkl);
            verify(row && Number(row[nuclear]) === 0 && Number(row[magnetic]) > 0,
                   "The saved fit contains a positive magnetic factor for the nuclear-forbidden reflection " + hkl);
        }
    }
    function checkAnalysisRows(table, block, category, variability, transition) {
        const model = table.sourceModel;
        function count(text) {
            const match = /\((\d+)\)\s*$/.exec(text);
            verify(match !== null, "The active selector publishes its concrete row count");
            return Number(match[1]);
        }
        const scope = [transition, block.displayText, category.displayText, variability.displayText].join(" / ");
        const promised = count(variability.displayText);
        compare(count(category.displayText), promised, "The selected category and parameter counts agree: " + scope);
        if (model.categoryFilter === "")
            compare(count(block.displayText), promised, "The datablock count agrees when all its categories are selected: " + scope);
        tryCompare(table, "count", promised, 1000, "The visible table model lists the promised number of parameters: " + scope);
        const paths = Probe.rows(model).map(row => String(row.path));
        compare(paths.length, promised, "The filter model preserves every promised row: " + scope);
        compare(new Set(paths).size, promised, "The active filters never repeat a parameter identity: " + scope);
        for (let row = 0; row < promised; ++row) {
            table.positionViewAtIndex(row, ListView.Contain);
            table.forceLayout();
            tryVerify(() => Ui.rendered(table.itemAtIndex(row)), 500, "Every promised parameter row becomes visible after scrolling: " + scope + " row " + (row + 1));
            compare(String(table.itemAtIndex(row).path), paths[row], "The rendered row is the actual matching parameter: " + scope);
        }
    }
    function test_analysis_filter_counts_match_every_rendered_row() {
        openMagneticFitExample();
        const controls = analysisParameters.createObject(appWindow.contentItem, {project: Session.project});
        verify(controls && waitForPolish(controls), "The census uses the rendered production Analysis Parameters group");
        const table = Review.find(controls, "parameters.list");
        const block = Review.find(controls, "parameters.datablock");
        const category = Review.find(controls, "parameters.category");
        const variability = Review.find(controls, "parameters.variability");
        verify(table && block && category && variability, "Analysis exposes the real table and all three selectors");
        const model = table.sourceModel;
        model.clearFilters();
        function select(blockIndex, categoryIndex, parameterIndex) {
            block.activated(blockIndex);
            category.activated(categoryIndex);
            variability.activated(parameterIndex);
        }
        const moments = model.categories.indexOf("atom_site_moment");
        verify(moments > 0, "The cobalt fit exposes its magnetic moment category");
        const expected = ["Co1.crystalaxis_x", "Co1.crystalaxis_y", "Co1.crystalaxis_z", "Co2.crystalaxis_y"];
        for (const categoryFirst of [true, false]) {
            model.clearFilters();
            if (categoryFirst) {
                category.activated(moments);
                variability.activated(ParameterFilterModel.Free);
            } else {
                variability.activated(ParameterFilterModel.Free);
                category.activated(moments);
            }
            tryCompare(table, "count", 4, 1000, "Magnetic moments (4) with Free parameters (4) lists four rows in either selection order");
            table.positionViewAtBeginning();
            table.forceLayout();
            verify(waitForPolish(table), "The four-row cobalt repro completes its Analysis layout");
            for (let i = 0; i < 4; ++i)
                verify(Ui.rendered(table.itemAtIndex(i)), "The four cobalt components are visible together without scrolling");
            checkAnalysisRows(table, block, category, variability, "Static census");
            const components = Probe.rows(model).map(row => String(row.rowLabel) + "." + String(row.name)).sort();
            compare(components, expected, "The four rows identify the independent cobalt components");
        }
        const blocks = Array.from(model.datablocks);
        verify(blocks.length >= 3, "The census covers the all, structure and experiment datablock choices");
        for (let b = 0; b < blocks.length; ++b) {
            select(b, 0, ParameterFilterModel.All);
            const categories = Array.from(model.categories);
            for (let c = 0; c < categories.length; ++c) {
                for (let v = 0; v < variability.count; ++v) {
                    select(b, c, v);
                    compare(model.datablockFilter, blocks[b], "The datablock selection survives the other filter changes");
                    compare(model.categoryFilter, categories[c], "The category selection survives the parameter filter changes");
                    checkAnalysisRows(table, block, category, variability, "Static census");
                }
            }
        }
        controls.destroy();
    }
    function test_analysis_filter_counts_survive_repeated_fit_publications_and_tabs() {
        openMagneticFitExample();
        repeatFitPreferences = {threads: Preferences.engineThreads, showResults: Preferences.showFitResults};
        Preferences.engineThreads = 1;
        Preferences.showFitResults = false;
        const fit = Session.project.fit;
        const publication = fitPublication.createObject(appWindow, {target: fit});
        verify(publication && publication.valid, "The repeat witness observes real fit publications");
        function analysisPage() {
            AppState.open(AppState.Page.Analysis);
            tryVerify(() => {
                const page = Ui.page(appWindow);
                return page && page.item && typeof page.item.showMainTab === "function"
                    && Ui.find(page.item, "parameters.list", true)
                    && Math.abs(page.mapToItem(appWindow.contentItem, 0, 0).x) < 1;
            }, 5000, "The real Analysis page returns to the viewport with its Parameters table");
            return Ui.page(appWindow).item;
        }
        function view() {
            const page = Ui.page(appWindow);
            const table = Ui.find(page, "parameters.list", true);
            const block = Ui.find(page, "parameters.datablock", true);
            const category = Ui.find(page, "parameters.category", true);
            const variability = Ui.find(page, "parameters.variability", true);
            verify(table && block && category && variability, "The current Analysis page has the real table and selectors");
            return {table, block, category, variability, model: table.sourceModel};
        }
        function check(transition) {
            const current = view();
            checkAnalysisRows(current.table, current.block, current.category, current.variability, transition);
        }
        function change(kind, key, transition) {
            const current = view();
            const model = current.model;
            const index = kind === "block" ? model.datablocks.indexOf(key)
                : kind === "category" ? model.categories.indexOf(key) : key;
            verify(index >= 0 && index < current[kind].count, "The selected filter option is offered: " + transition);
            current[kind].activated(index);
            const selected = kind === "block" ? model.datablockFilter
                : kind === "category" ? model.categoryFilter : model.variability;
            compare(selected, key, "The production selector applies the requested filter: " + transition);
            check(transition);
        }
        analysisPage();
        const blocks = Array.from(view().model.datablocks);
        const structure = blocks.find(key => key.startsWith("structure:"));
        const experiment = blocks.find(key => key.startsWith("experiment:"));
        verify(structure && experiment, "The repeat witness covers both structure and experiment datablocks");
        change("category", "atom_site_moment", "Initial magnetic category");
        change("variability", ParameterFilterModel.Free, "Initial free moments");
        for (let round = 0; round < 3; ++round) {
            if (round > 0) {
                const moment = Probe.rows(Session.project.parameters).find(row =>
                    row.category === "atom_site_moment" && row.free);
                verify(moment !== undefined, "A subsequent fit can start from a fresh magnetic parameter edit");
                const start = moment.parameter.value + .02;
                moment.parameter.value = start;
                compare(moment.parameter.value, start, "The edited moment reaches the live project before the next fit");
                tryCompare(Session.project, "calculating", false, 15000, "The edited example finishes recalculating");
            }
            const before = publication.count;
            verify(fit.available, "Each repeat round admits a real fit");
            fit.start();
            verify(fit.running, "The fit starts before the page switch");
            AppState.open(AppState.Page.Experiment);
            tryVerify(() => publication.count > before && !fit.running, 25000,
                      "A new fit result is published while Analysis is offscreen");
            verify(Probe.rows(fit.results.agreement).some(row => row.place >= 0),
                   "The new publication contains real measured agreement values");
            const page = analysisPage();
            check("Round " + (round + 1) + " after publication and returning to Analysis");
            page.showMainTab(1);
            tryCompare(page, "mainTabIndex", 1, 1000, "The repeat reaches the Correlations tab");
            check("Round " + (round + 1) + " after Correlations");
            page.showMainTab(0);
            tryCompare(page, "mainTabIndex", 0, 1000, "The repeat returns to the Pattern tab");
            check("Round " + (round + 1) + " after Pattern");
            change("block", structure, "Structure datablock");
            change("category", round % 2 === 0 ? "cell" : "atom_site_moment", "Structure category");
            change("variability", ParameterFilterModel.Free, "Free structure parameters");
            change("category", round % 2 === 0 ? "atom_site_moment" : "cell", "Second structure category");
            change("variability", ParameterFilterModel.All, "All structure parameters");
            change("block", experiment, "Experiment datablock");
            change("category", "instrument", "Instrument category");
            change("variability", ParameterFilterModel.Fixed, "Fixed instrument parameters");
            change("block", "", "All datablocks");
        }
        compare(publication.count, 3, "The filter and tab sequence spans three fresh fit publications");
        publication.destroy();
    }
    function test_published_magnetic_start_reaches_the_reference_minimum() {
        openMagneticReferenceExample();
        const moments = Probe.rows(Session.project.parameters).filter(row => row.category === "atom_site_moment" && row.free);
        const start = new Map(moments.map(row => [row.rowLabel + "." + row.name, row.parameter.value]));
        // The published start in the example's PROVENANCE makes the moments
        // visible before fitting. The FullProf comparison keeps that start.
        const expected = [["Co1.crystalaxis_x", 2], ["Co1.crystalaxis_y", 2],
                          ["Co1.crystalaxis_z", 2], ["Co2.crystalaxis_y", 2]];
        compare(start.size, expected.length, "The published project declares four free moment starts");
        compare(expected.map(([key]) => start.get(key)), expected.map(([, value]) => value),
                "The published project starts at Co1 (2, 2, 2) and Co2 My = 2 μB");
        repeatFitPreferences = {threads: Preferences.engineThreads, showResults: Preferences.showFitResults};
        Preferences.engineThreads = 1;
        Preferences.showFitResults = false;
        const fit = Session.project.fit;
        verify(fit.available, "The published two-magneton components admit their fit");
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 55000, "The app publishes the fit from the published start");
        compare(fit.outcome, "success", "The published start converges");
        const result = Probe.rows(fit.results.agreement).find(row => row.place >= 0);
        verify(result, "The fit publishes the observed bank's agreement");
        const rwp = Number(result.values[1]);
        const path = ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_2k");
        const reference = JSON.parse(SettingsProof.text(path, "expected.json")).variants["form-factor-j0"].quantities.rwp;
        verify(Number.isFinite(rwp) && Math.abs(rwp / 100 - reference.value) <= reference.value * reference.tol_rel,
               "The continuous FCJ fit reaches the independent FullProf Rwp interval: Rwp=" + rwp);
    }
    function test_fit_from_zero_moments_reaches_reference_and_logs_start() {
        Preferences.loggingLevel = "Info";
        Preferences.engineThreads = 1;
        function fit(zero) {
            openMagneticReferenceExample();
            const moments = () => Probe.rows(Session.project.parameters).filter(row => row.category === "atom_site_moment" && row.free);
            compare(moments().length, 4, "The 2.3 K fit uses the four free moment components");
            if (zero)
                for (const row of moments())
                    row.parameter.value = 0;
            const values = moments().map(row => row.parameter.value);
            verify(zero ? values.every(value => value === 0) : values.some(value => value !== 0),
                   "The fit receives either the published magnetic start or an all-zero start");
            verify(OnboardingProbe.startHostLog().length > 0, "The test observes the actual fit log");
            const model = Session.project.fit;
            verify(model.available, "The real project admits a fit with the requested moment start");
            model.start();
            tryVerify(() => !model.running && model.outcome !== "", 55000, "The actual minimizer publishes its completed result");
            const log = OnboardingProbe.finishHostLog();
            const notice = log.split("\n").filter(line => /moment/i.test(line) && /start|seed|initial/i.test(line) && /\b1(?:\.0+)?\s*(?:[µμ]B|mu[_ ]?B|Bohr magneton)/i.test(line));
            const rows = Probe.rows(model.results.agreement);
            const result = rows.find(row => row.place >= 0);
            verify(result !== undefined, "The completed 2.3 K fit publishes its measured dataset agreement");
            const rwp = Number(result.values[1]) / 100;
            return {rwp, notices: notice.length, components: moments().map(row => ({
                name: "param." + row.rowLabel + "." + row.name + ".value", value: row.parameter.value
            }))};
        }
        const baseline = fit(false);
        const fromZero = fit(true);
        console.log("MAGNETIC_FIT_STARTS " + JSON.stringify({baseline, fromZero}));
    }
    function clickSidebarControl(name) { Ui.click(test, Probe, appWindow, name, true); }
    function clickPropagationControl(name) {
        let control;
        tryVerify(() => (control = Ui.find(Ui.page(appWindow), name, true)) !== null, 3000,
                  "The propagation group contains its named control: " + name);
        Ui.clickDrawn(test, appWindow, control);
    }
    function propagationTable(group) {
        const table = findChild(group, "propagationVectors.list");
        verify(table !== null, "Propagation vectors are displayed in the real row table");
        return table;
    }
    function propagationRows(table) {
        return Probe.rows(table.sourceModel).map(row => [row.id, row.vector]);
    }
    function propagationEditor(table, row) {
        const name = "propagationVector.vector." + row;
        tryVerify(() => table.itemAtIndex(row) && findChild(table.itemAtIndex(row), name), 3000,
                  "The displayed propagation row has its actual editable vector field");
        return findChild(table.itemAtIndex(row), name);
    }
    function enterPropagation(table, row, value) {
        const target = propagationEditor(table, row);
        Ui.clickDrawn(test, appWindow, target);
        let editor;
        tryVerify(() => {
            editor = findChild(table.itemAtIndex(row), "propagationVector.vector." + row);
            return editor && editor.activeFocus;
        }, 5000, "The current vector delegate receives keyboard focus after the click");
        editor.selectAll();
        const punctuation = {"/": Qt.Key_Slash, ",": Qt.Key_Comma, ".": Qt.Key_Period};
        for (const character of value)
            keyClick(punctuation[character] ?? (Qt.Key_0 + Number(character)));
        compare(editor.text, value, "The typed vector is in the field before Return");
        keyClick(Qt.Key_Return);
        return editor;
    }
    function renderedRefusal(matches, expected, name = "change.error") {
        const dialog = findChild(appWindow, name);
        verify(dialog !== null, "The App has a rendered refusal dialog");
        tryCompare(dialog, "opened", true, 3000, "A refused edit opens the App's diagnostic for " + expected);
        const label = findChild(dialog.contentItem, name + ".message");
        verify(label && label.visible && matches(label.text),
               "The rendered diagnostic matches the attempted change: " + expected + " (" + (label?.text ?? "") + ")");
        const text = label.text;
        if (name === "change.error")
            verify(Probe.rows(Session.loadWarnings).some(row => row.message.includes(text)),
                   "Messages keeps the same model refusal as the rendered dialog");
        dialog.close();
        tryCompare(dialog, "visible", false, 2000, "The refusal dialog releases keyboard and pointer input");
        return text;
    }
    function incompatiblePropagation(vector, repeat) {
        const cell = "k = " + vector + " needs a cell " + repeat + " as long along a";
        renderedRefusal(text => text.includes(cell) &&
                        text.includes("which this magnetic group's cell cannot carry") &&
                        /choose a group with that cell, or a k this cell carries/i.test(text),
                        cell + " and the route to a compatible magnetic cell");
    }
    function test_k_editor_refuses_without_changing_the_saved_model() {
        const propagation = group("parent_propagation_vector");
        const table = propagationTable(propagation);
        compare(propagationRows(table), [["1", "0,0,0"]], "Primitive cobalt starts at the one zero vector");
        Ui.saveProject(this, Session, "The valid propagation model saves before the refused edit");
        const before = SettingsProof.text(scratch, "structures/cosio.edi");
        const editor = enterPropagation(table, 0, "1/3,0,0");
        incompatiblePropagation("1/3,0,0", "3 times");
        tryCompare(editor, "text", "0,0,0", 3000, "The vector field restores zero after Return");
        if (editor.activeFocus)
            keyClick(Qt.Key_Tab);
        tryVerify(() => !editor.activeFocus, 3000, "The diagnostic and Tab leave the refused vector editor unfocused");
        compare(propagationEditor(table, 0).text, "0,0,0", "The vector field remains zero after focus leaves it");
        compare(propagationRows(table), [["1", "0,0,0"]], "The refused edit leaves the actual table model unchanged");
        Ui.saveProject(this, Session, "A refused k edit leaves a saveable consistent model");
        compare(SettingsProof.text(scratch, "structures/cosio.edi"), before, "A refused GUI propagation edit writes no change to the model");
    }
    function bnsSelectors() {
        const magnetic = group("space_group_magn");
        const number = findChild(magnetic, "magneticSpaceGroup.numberBns");
        const name = findChild(magnetic, "magneticSpaceGroup.nameBns");
        verify(number && number.visible && number.searchable && name && name.visible && name.searchable,
               "The magnetic group exposes both searchable BNS selectors");
        compare([number.title, name.title], ["Number BNS", "Name BNS"], "Both BNS fields retain their distinct labels");
        return {number, name};
    }
    function chooseCombo(box, index) {
        Ui.clickDrawn(test, appWindow, box);
        tryCompare(box.popup, "opened", true, 2000, "Pointer input opens the choice list: " + box.objectName);
        const list = box.popup.contentItem;
        if (box.searchable) {
            const search = findChild(list.headerItem, "comboBox.search");
            verify(search && search.visible, "The BNS catalogue displays its search input");
            mouseClick(search);
            verify(SettingsProof.type(search, box.textAt(index)), "Keyboard input searches the actual catalogue");
            compare(search.text, box.textAt(index), "The exact catalogue entry is typed into the search field");
            keyClick(Qt.Key_Return);
        } else {
            list.positionViewAtIndex(index, ListView.Contain);
            list.forceLayout();
            tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 2000,
                      "The chosen row is rendered in the open list");
            mouseClick(list.itemAtIndex(index));
        }
        tryCompare(box.popup, "visible", false, 3000, "Selecting the rendered choice closes its list");
    }
    function test_catalogue_count_and_selector_operator_replacement() {
        const {number, name} = bnsSelectors();
        compare([number.count, name.count], [1651, 1651], "Both selectors contain every independently counted BNS group");
        const names = Array.from({length: name.count}, (_, i) => name.textAt(i));
        const numbers = Array.from({length: number.count}, (_, i) => number.textAt(i));
        const grey = numbers.indexOf("62.442");
        const typeIV = numbers.indexOf("1.3");
        verify(grey >= 0 && typeIV >= 0, "The grey and type-IV identities appear in the BNS number catalogue");
        verify(/^P\s*n\s*m\s*a/i.test(names[grey]), "The number and name lists pair the independent grey Pnma identity");
        chooseCombo(name, grey);
        tryCompare(number, "displayText", "62.442", 5000, "Choosing the grey name updates the linked BNS number");
        tryCompare(Session.project, "calculating", false, 15000, "The accepted group selection recalculates through the core");
        const moments = Probe.rows(Session.project.parameters).filter(row => row.category === "atom_site_moment");
        verify(moments.length >= 6 && moments.every(row => Number(row.value) === 0), "Selecting grey Pnma replaces signed operators and fixes every moment at zero");
        Ui.saveProject(this, Session, "The selected grey group saves through the native writer");
        const before = SettingsProof.text(scratch, "structures/cosio.edi");
        verify(before.includes("62.442") && /x,y,z,-1/.test(before.replace(/\s+/g, "")), "The saved BNS identity and negative-time identity agree after selection");
        chooseCombo(number, typeIV);
        renderedRefusal(text => /propagation|translation|lattice|magnetic/i.test(text), "incompatible BNS translation");
        compare(name.displayText, names[grey], "A refused BNS number keeps the linked grey group name");
        Ui.saveProject(this, Session, "A refused incompatible selector choice leaves a saveable prior model");
        compare(SettingsProof.text(scratch, "structures/cosio.edi"), before, "The selector cannot replace operators with a group incompatible with the current propagation");
    }
    function test_primitive_propagation_add_refuses_without_losing_rows() {
        const vectors = group("parent_propagation_vector");
        const table = propagationTable(vectors);
        compare(propagationRows(table), [["1", "0,0,0"]], "Primitive cobalt starts with its one zero propagation row");
        Ui.saveProject(this, Session, "The primitive model saves before the refused addition");
        const before = SettingsProof.text(scratch, "structures/cosio.edi");
        clickPropagationControl("propagationVectors.append");
        renderedRefusal(text => /'1' and '2' are the same vector/i.test(text), "the duplicate zero proposal");
        compare(propagationRows(table), [["1", "0,0,0"]], "A refused Add keeps the one original propagation vector");
        const editor = enterPropagation(table, 0, "1/2,0,0");
        incompatiblePropagation("1/2,0,0", "twice");
        tryCompare(editor, "text", "0,0,0", 3000, "The refused Edit also restores the original field value");
        Ui.saveProject(this, Session, "The refused Add and Edit preserve a saveable magnetic model");
        compare(SettingsProof.text(scratch, "structures/cosio.edi"), before, "The refused changes preserve every prior row and operator");
    }
    function test_propagation_rows_add_remove_and_refuse_duplicates_data() {
        return [{tag: "fraction-first", first: "1/2", duplicate: "0.5"},
                {tag: "decimal-first", first: "0.5", duplicate: "1/2"}];
    }
    function test_propagation_rows_add_remove_and_refuse_duplicates(data) {
        Session.closeProject();
        scratch = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/magnetic_pnma/propagation-project"));
        const file = "structures/cosio.edi";
        const original = SettingsProof.text(scratch, file);
        const other = data.duplicate + ",0,0";
        verify(original.includes("1/2,0,0") &&
               SettingsProof.write(scratch, file, original.replace("1/2,0,0", other)),
               "The period-22 fixture starts with a half order and leaves zero available to Add");
        verify(Session.openProject(scratch), "The period-22 add and edit control opens");
        const vectors = group("parent_propagation_vector");
        const table = propagationTable(vectors);
        compare(propagationRows(table), [["1", other]], "The supercell starts with one half-order row");
        const removes = () => Render.descendants(vectors).filter(item => /^propagationVector\.remove\.\d+$/.test(item.objectName));
        verify(removes().length === 1 && !removes()[0].enabled, "The final propagation row cannot be removed");
        verify(!Render.descendants(vectors).some(item => /enable|active/i.test(item.objectName || "") && "checked" in item),
               "Propagation rows have no enable toggle");
        const add = findChild(vectors, "propagationVectors.append");
        verify(add && add.width > vectors.width * .6 &&
               add.mapToItem(vectors, 0, 0).y >= table.mapToItem(vectors, 0, table.height).y,
               "A wide Add vector button sits below the propagation table");
        clickPropagationControl(add.objectName);
        tryCompare(table, "count", 2, 3000, "Add creates a second row with the distinct zero vector");
        compare(propagationRows(table), [["1", other], ["2", "0,0,0"]],
                "Add keeps the half-order vector and proposes zero");
        const half = data.first + ",0,0";
        enterPropagation(table, 0, half);
        const held = [["1", half], ["2", "0,0,0"]];
        tryVerify(() => JSON.stringify(propagationRows(table)) === JSON.stringify(held), 3000,
                  "The typed alternative spelling of the half-order row is accepted");
        Ui.saveProject(this, Session, "The two accepted propagation rows save");
        const before = SettingsProof.text(scratch, file);
        clickPropagationControl(add.objectName);
        renderedRefusal(text => /'2' and '3' are the same vector/i.test(text), "duplicate zero rows 2 and 3");
        compare(propagationRows(table), held, "The duplicate Add preserves both accepted rows");
        for (const value of [data.duplicate + ",0,0", "1/3,0,0"]) {
            const editor = enterPropagation(table, 1, value);
            if (value.startsWith("1/3")) {
                incompatiblePropagation(value, "3 times");
            } else {
                renderedRefusal(text => /'1' and '2' are the same vector/i.test(text), "equivalent half-order rows 1 and 2");
            }
            tryCompare(editor, "text", "0,0,0", 3000, "A refused k edit restores the previous row after Return");
            compare(propagationRows(table), held, "Each refused Edit preserves both accepted rows");
            Ui.saveProject(this, Session, "The refused Edit keeps a valid saveable row set");
            compare(SettingsProof.text(scratch, file), before, "Duplicate and incompatible edits preserve every saved propagation row");
        }
        verify(removes().length === 2 && removes().every(item => item.enabled), "Every row can be removed while another remains");
        clickPropagationControl("propagationVector.remove.1");
        tryCompare(table, "count", 1, 3000, "Removing a propagation row leaves its peer intact");
        compare(propagationRows(table), [["1", half]], "Removal preserves the original half-order row");
        const lastRow = revealMagneticRow(table, 0);
        const remove = findChild(lastRow, "propagationVector.remove.0");
        verify(removes().length === 1 && remove && !remove.enabled, "Removal disables as soon as the last remaining row is drawn");
    }
    function test_named_magcif_import_uses_the_app_loader_data() {
        return [{tag: "isodistort", file: "isodistort.mcif"}, {tag: "fullprof", file: "cosio1.mcif"}];
    }
    function test_named_magcif_import_uses_the_app_loader(data) {
        const before = Probe.rows(Session.project.structures).length;
        verify(Session.project.loadStructure(Probe.repoUrl("tests/fixtures/magnetic_pnma/cosio/" + data.file)), "The app imports each independently supplied magnetic CIF");
        compare(Probe.rows(Session.project.structures).length, before + 1, "MagCIF import adds one structure through the core loader");
        verify(Probe.rows(Session.project.currentStructure.categories).some(row => row.categoryId === "atom_site_moment"),
               "The imported magnetic category reaches the actual app model");
        if (data.tag === "isodistort") {
            function checkModes() {
                const modes = Session.project.currentStructure.symmetryModes;
                compare(modes.modeCount, 4, "The ISODISTORT file admits all four declared modes");
                const amplitudes = Probe.rows(modes);
                compare(amplitudes.map(row => [row.modeNumber, row.mode, row.amplitude]),
                        [["1", "Ag_1(a)", 0], ["2", "Ag_2(a)", 0], ["3", "Ag_3(a)", 0], ["4", "A'(a)", 0]],
                        "The admitted mode names and amplitudes match the independent MagCIF rows");
            }
            checkModes();
            verify(Session.project.currentStructure.modeFamilies.includes("mag"),
                   "The imported ISODISTORT basis is active");
            const name = Session.project.currentStructure.name;
            Ui.saveProject(this, Session, "The admitted mode basis saves through the project writer");
            Session.closeProject();
            verify(Session.openProject(scratch), "The project with its imported mode basis reopens");
            const structures = Probe.rows(Session.project.structures);
            const index = structures.findIndex(row => row.name === name);
            verify(index >= 0, "The saved project retains the imported ISODISTORT structure");
            Session.project.currentStructureIndex = index;
            checkModes();
            // ADR-0078 keeps moments derived while the imported family is active.
            const active = momentFormView("Crystal axes");
            verify(active.editors.every(cell => cell.readOnly),
                   "The admitted mode basis owns the crystal-axis moments");
            compare(Session.project.currentStructure.setModeFamilies([]), "",
                    "The private imported structure admits the Atom-based edit");
            tryCompare(Session.project.currentStructure.symmetryModes, "modeCount", 0, 3000,
                       "The Atom-based structure no longer derives its moments from modes");

            const crystal = momentFormView("Crystal axes", true);
            compare(crystal.table.itemAtIndex(0).label, "Co1_1",
                    "The first imported cobalt site permits all three crystal-axis edits");
            crystal.table.positionViewAtIndex(1, ListView.Contain);
            crystal.table.forceLayout();
            tryVerify(() => {
                const row = crystal.table.itemAtIndex(1);
                if (!row)
                    return false;
                Ui.scrollIntoView(row);
                return Ui.rendered(row);
            }, 2000, "The imported symmetry-restricted cobalt row is rendered");
            const restricted = crystal.table.itemAtIndex(1);
            compare(restricted.label, "Co2_1", "The second imported cobalt site is the My-only site");
            const restrictedEditors = ["mx", "my", "mz"]
                .map(axis => findChild(restricted, "atomSiteMoment." + axis + ".1"));
            verify(restrictedEditors.every(cell => cell && cell.visible),
                   "The My-only site displays all three crystal-axis cells");
            compare(restrictedEditors.map(cell => cell.enabled && !cell.readOnly && cell.clickOpensMenu),
                    [false, true, false], "Site symmetry allows only My to be edited at Co2_1");

            const {editors} = momentFormView("Cartesian", true);
            const cell = editors[0];
            const popup = momentPopup(cell);
            const value = Ui.parameterPopupItem(test, cell, popup, "value");
            verify(value && value.visible && value.enabled && !value.readOnly,
                   "The independent Co1_1 Cartesian moment opens an editable value popup");
            popup.close();
            tryCompare(popup, "visible", false, 2000, "Closing the moment value popup releases input");
            const location = SettingsProof.emptyDirectory();
            verify(SettingsProof.write(location, "invalid.mcif", "# Missing the magnetic CIF data block\n"),
                   "The invalid input witness has no CIF data block");
            verify(!Session.project.loadStructure(location.toString() + "/invalid.mcif"),
                   "The same App loader refuses an invalid magnetic CIF");
            renderedRefusal(text => /CIF|data block|structure/i.test(text), "invalid magnetic CIF", "refusal.dialog");
            compare(Probe.rows(Session.project.structures).length, before + 1,
                    "Refusing an invalid magnetic CIF preserves the saved structures");
        }
    }

    function test_compact_sidebar_ion_can_be_selected() {
        Ui.inCompactWindow(test, appWindow, () => {
            click("appBar.tab.structure");
            Ui.showSidebar(test, Probe, appWindow);
            tryCompare(AppState, "sideMoving", false, 2000, "The sidebar has finished moving");
            groups("structure", "basic");
            Ui.expandGroup(test, Probe, appWindow, "group.atom_site_moment");
            const table = findChild(Ui.page(appWindow), "atomSiteMoments.list");
            let ion;
            tryVerify(() => table?.itemAtIndex(0) && (ion = findChild(table.itemAtIndex(0), "atomSiteMoment.ion.0")),
                      5000, "The compact Structure view renders the cobalt row and its Ion selector");
            compare(ion.currentText, "Co2+", "The compact row starts with the authored cobalt ion");
            const point = Ui.compactClickPoint(test, ion);
            mouseClick(ion, point.x, point.y);
            tryCompare(ion.popup, "opened", true, 2000, "The Ion list opens from the scrolled compact sidebar");
            const index = Array.from({length: ion.count}, (_, i) => i).find(i => ion.textAt(i) === "none");
            verify(index !== undefined, "The real Ion list offers none for the cobalt site");
            const list = ion.popup.contentItem;
            tryVerify(() => list.itemAtIndex(index) !== null, 2000, "The list renders the none choice");
            const option = list.itemAtIndex(index);
            const choice = Ui.compactClickPoint(test, option);
            mouseClick(option, choice.x, choice.y);
            tryVerify(() => {
                const currentTable = findChild(Ui.page(appWindow), "atomSiteMoments.list");
                const row = currentTable?.itemAtIndex(0);
                if (!row) return false;
                const selector = findChild(row, "atomSiteMoment.ion.0");
                const moment = findChild(row, "atomSiteMoment.mx.0");
                return selector?.currentText === "none" && moment && moment.item === null;
            }, 3000, "The clicked Ion choice shows none and removes the moment from the same cobalt row");
        });
    }
}
