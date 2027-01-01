// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import "NativeTurn.js" as Turn
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "FileSpelling.js" as FileSpelling
import "SaveOutcome.js" as SaveOutcome

TestCase {
    id: test
    name: "MagneticStructureType"
    when: windowShown
    property var app
    property string selector: ""
    readonly property string mixedChild: "isodistort-output"
    readonly property var familyCategories: ({
            displ: "displacive",
            occ: "occupancy",
            strain: "strain",
            mag: "magnetic"
        })
    readonly property var rotationValues: [-.014, .030, .040, -.014, .030, .040, -.014, .030, .040, -.014]
    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        RunLog.dismissCrash();
        AppState.reset();
        app = Ui.createTestWindow(application, 1400, 1000);
        verify(app && waitForRendering(app.contentItem), "Magnetic type checks use the rendered production application");
    }
    function init() {
        selector = Turn.begin(test, Probe, message => test.warn(message));
    }
    function cleanup() {
        const dialogs = Probe.objectsWithProperty(app, "opened").filter(item => item.opened && typeof item.close === "function");
        for (const dialog of dialogs)
            dialog.close();
        Session.closeProject();
        Turn.end(selector, message => test.warn(message));
    }
    function cleanupTestCase() {
        if (app)
            app.destroy();
    }
    function copyInput(name) {
        const reference = Probe.referenceUrl(name);
        const defaultRoot = Probe.repoUrl("tests/fixtures/e04_t1/reference").toString() + "/";
        if (!reference.toString().startsWith(defaultRoot))
            return SettingsProof.copyProject(reference);
        if (name === "wish")
            return SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/projects/pd-neut-tof_ho2bacuo5-wish/project"));

        // The raw Qt tier has no Python fixture setup. Use the same authored
        // inputs as its Python actor, preserving the normal folder-open route.
        const fixture = Qt.resolvedUrl("../../fixtures/magnetic_type");
        const snapshot = JSON.parse(SettingsProof.text(fixture, "native-inputs.json"));
        const files = snapshot.projects[name];
        verify(files && "project.edi" in files, "The native fixture has its project record: " + name);
        const work = SettingsProof.emptyDirectory();
        for (const [file, index] of Object.entries(files))
            verify(SettingsProof.write(work, file, snapshot.contents[index]), "Copy authored fixture file " + file);
        return work;
    }
    function openInput(name) {
        openProject(copyInput(name));
    }
    function openProject(location) {
        verify(Session.openProject(location), "The application opens the captured or saved mode project");
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000, "The magnetic input's real workflow pages finish preparing");
        tryCompare(Session.project, "calculating", false, 15000, "The magnetic input calculation finishes before editing");
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.waitForWorkflowPage(test, app);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
    }
    function groups(tier) {
        Ui.selectSidebarTab(test, Ui.page(app), tier);
        verify(waitForPolish(app.contentItem), "The selected sidebar completes its category layout");
        return Render.descendants(Ui.page(app)).filter(item => item.categoryId !== undefined && item.objectName === "group." + item.categoryId && item.shown && Ui.inPane(Ui.target(item)));
    }
    function group(id, tier = "basic", render = true) {
        const found = groups(tier).filter(item => item.categoryId === id);
        compare(found.length, 1, "The selected sidebar contains exactly one " + id + " group");
        const owner = found[0];
        if (!render && owner.collapsed) {
            press(Ui.target(owner), false);
            tryCompare(owner, "collapsed", false, 2000, "The mode group opens from its visible header");
        }
        Ui.expandGroup(test, Probe, app, "group." + id);
        return owner;
    }
    function press(item, render = true) {
        Ui.scrollIntoView(item);
        if (render) {
            app.update();
            verify(waitForRendering(app.contentItem), "The pointer target finishes its rendered layout");
        }
        const point = Ui.clickPoint(item);
        verify(point && item.enabled, "A real visible enabled control receives the pointer: " + item.objectName);
        let inputDelay = 0;
        for (let parent = item.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                inputDelay = Math.max(inputDelay, parent.pressDelay + 1);
        mouseClick(item, point.x, point.y, undefined, undefined, inputDelay);
        if (render) {
            app.update();
            verify(waitForRendering(app.contentItem), "The real pointer action produces its rendered result");
        }
    }
    function structureCell(column) {
        Ui.waitForWorkflowPage(test, app);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        Ui.expandGroup(test, Probe, app, "group.structures");
        let table;
        tryVerify(() => {
            table = Ui.find(Ui.page(app), "structures.list", true);
            return table && table.count > 0;
        }, 2000, "The expanded Structures table has a real current row");
        const index = Session.project.currentStructureIndex;
        let cell;
        tryVerify(() => {
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(index);
            cell = row && findChild(row, "structures." + column + "." + index);
            return cell && cell.visible;
        }, 2000, "The Structures table renders the current " + column + " cell");
        return cell;
    }
    function openCellMenu(cell) {
        tryVerify(() => !Ui.moving(Ui.page(app)), 2000, "The Structure sidebar settles before opening the cell menu");
        Ui.clickDrawn(test, app, cell);
        const menu = findChild(cell, cell.objectName + ".menu");
        verify(menu, "The current structure cell owns a menu: " + cell.objectName);
        tryCompare(menu, "opened", true, 2000, "The visible structure cell opens its own menu");
        return menu;
    }
    function menuOption(menu, token) {
        const option = Array.from({
            length: menu.count
        }, (_, index) => menu.itemAt(index)).find(item => item.objectName.endsWith(".option." + token));
        verify(option, "The current structure menu lists " + token);
        return option;
    }
    function chooseStructure(token) {
        press(menuOption(openCellMenu(structureCell("structure")), token), false);
    }
    function acceptCreateStructure() {
        const count = Session.project.structures.count;
        Ui.click(test, Probe, app, "structures.create");
        const create = findChild(app, "structures.createDialog");
        tryCompare(create, "opened", true, 2000, "Create opens the structure dialog");
        press(create.standardButton(Dialog.Ok), false);
        tryCompare(Session.project.structures, "count", count + 1, 2000, "Accepting Create adds exactly one structure");
        tryCompare(create, "visible", false, 2000, "The Create dialog releases the Structures sidebar after acceptance");
    }
    function choose(combo, label) {
        const index = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).indexOf(label);
        verify(index >= 0, "The real selector contains the requested choice " + label);
        press(combo);
        tryCompare(combo.popup, "opened", true, 2000, "Pointer input opens the selector");
        const popup = combo.popup;
        const list = popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 2000, "The requested choice is visibly instantiated");
        press(list.itemAtIndex(index));
        tryVerify(() => !popup || !popup.opened, 2000, "The selector closes after pointer selection, including when its row is replaced");
    }
    function identifies(item, suffix) {
        return String(item.uid || "").toLowerCase().replace(/-/g, "_").endsWith(suffix) || String(item.objectName || "").toLowerCase().startsWith("generated.") && String(item.objectName).toLowerCase().replace(/-/g, "_").endsWith(suffix);
    }
    function field(owner, suffix, title) {
        const found = Render.descendants(owner).filter(item => item.visible && (identifies(item, suffix) || item.title === title || item.label === title));
        verify(found.length > 0, "The category visibly exposes " + title);
        return found[0];
    }
    function value(item) {
        return String(item.fieldValue ?? item.displayText ?? item.text ?? "");
    }
    function readOnly(item) {
        verify(item.readOnly === true || item.editable === false || !item.enabled, "The derived dictionary field is read-only: " + item.objectName);
    }
    function test_a_create_defaults_to_crystal() {
        openInput("crystal");
        acceptCreateStructure();
        compare(structureCell("structure").token, "crystal", "Create makes a Crystal structure");
        const ids = groups("basic").map(item => item.categoryId).concat(groups("extras").map(item => item.categoryId));
        verify(ids.includes("space_group"), "Crystal exposes its ordinary space group");
        verify(!ids.some(id => /magn|moment|parent_space_group|propagation/.test(id)), "Crystal exposes no magnetic groups, including moments");
    }
    function test_b_magnetic_cif_selects_magnetic() {
        openInput("magnetic");
        compare(structureCell("structure").token, "magnetic", "A magnetic CIF opens as Magnetic even before a moment edit");
        const ids = groups("basic").map(item => item.categoryId);
        verify(ids.includes("space_group_magn") && !ids.includes("space_group"), "Magnetic space group replaces Space group on Main");
        Session.closeProject();
        checkAtomBasedCoSiOModes();
    }
    function test_c_switch_to_magnetic_opens_the_parent_popup() {
        openInput("crystal");
        const before = Session.project.currentStructure.text.text;
        chooseStructure("magnetic");
        const dialog = confirmation();
        compare(Session.project.currentStructure.text.text, before, "The confirmation leaves the current structure untouched");
        press(dialog.standardButton(Dialog.Ok) ?? dialog.standardButton(Dialog.Yes), false);
        tryVerify(() => Probe.objectsWithProperty(app, "opened").some(item => item.opened && item.objectName === "structures.magneticPopup"), 1000, "Crystal to Magnetic opens the parent candidate popup");
        compare(Session.project.currentStructure.text.text, before, "Opening candidate selection preserves the parent structure");
    }
    function confirmation() {
        let dialog;
        tryVerify(() => {
            dialog = Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.objectName === "structures.typeDialog.confirm");
            return !!dialog;
        }, 2000, "Switching the structure type requires its visible confirmation");
        return dialog;
    }
    function test_d_return_to_crystal_requires_confirmation() {
        openInput("magnetic");
        const before = Session.project.currentStructure.text.text;
        chooseStructure("crystal");
        let dialog = confirmation();
        press(dialog.standardButton(Dialog.Cancel) ?? dialog.standardButton(Dialog.No));
        tryCompare(dialog, "visible", false, 2000, "Cancelling dismisses the modal and returns input to the Structures row");
        compare(structureCell("structure").token, "magnetic", "Cancelling keeps the magnetic structure type");
        compare(Session.project.currentStructure.text.text, before, "Cancelling retains the nonzero moments and every scientific declaration");
        chooseStructure("crystal");
        dialog = confirmation();
        press(dialog.standardButton(Dialog.Ok) ?? dialog.standardButton(Dialog.Yes) ?? dialog.standardButton(Dialog.Discard));
        tryCompare(structureCell("structure"), "token", "crystal", 2000, "Confirming returns the structure to Crystal");
        compare(Session.project.currentStructure.spaceGroup.itNumber, 62, "Ignoring time reversal returns the magnetic group's own Pnma space group");
        verify(!/_atom_site_moment\.|_space_group_magn\./i.test(Session.project.currentStructure.text.text), "Returning to Crystal drops the magnetic moments and magnetic symmetry from the file");
    }
    function test_e_bns_fields_are_linked_and_searchable() {
        openInput("magnetic");
        const owner = group("space_group_magn");
        const number = field(owner, ".number_bns", "Number BNS");
        const name = field(owner, ".name_bns", "Name BNS");
        for (const control of [number, name]) {
            verify(typeof control.textAt === "function" && control.searchThreshold === 0, "Both linked BNS fields expose the searchable selector used by Space group");
        }
        const target = Array.from({
            length: number.count
        }, (_, i) => number.textAt(i)).find(text => /62\.442/.test(text));
        verify(target, "The BNS number selector contains Pnma's grey group");
        choose(number, target);
        verify(/Pnma.*1/.test(value(name)), "Choosing the grey BNS number updates the linked BNS name");
        const ordinary = Array.from({
            length: name.count
        }, (_, i) => name.textAt(i)).find(text => text.replace(/\s/g, "") === "Pnma");
        verify(ordinary, "The BNS name selector offers the ordinary Pnma magnetic subgroup");
        choose(name, ordinary);
        verify(/62\.441/.test(value(number)), "Choosing Pnma by name updates the linked BNS number");
    }
    function test_f_setting_shows_the_nontrivial_transform() {
        openInput("shifted");
        const setting = field(group("space_group_magn"), ".pp_abc", "Setting");
        compare(value(setting), "a,b,c;1/4,0,0", "Setting shows the supplied quarter-cell transform to standard BNS");
    }
    function test_g_crystal_system_is_read_only() {
        openInput("magnetic");
        const system = field(group("space_group_magn"), ".crystal_system", "Crystal system");
        compare(value(system).toLowerCase(), "orthorhombic", "The magnetic group's derived crystal system is displayed");
        readOnly(system);
        verify(!/crystal_system/i.test(Session.project.currentStructure.text.text), "The displayed crystal system is never saved as an invented dictionary item");
    }
    function test_h_derived_symbols_are_read_only_on_extra() {
        openInput("magnetic");
        const main = group("space_group_magn");
        const fields = [[".name_uni", "Name UNI", "Pnma.1"], [".number_og", "Number OG", "62.1.502"], [".name_og", "Name OG", "Pnma"], [".point_group_name_uni", "Point group name UNI", "mmm.1"], [".point_group_number_litvin", "Point group number Litvin", "8.1.24"]];
        verify(!Render.descendants(main).some(item => item.visible && fields.some(row => identifies(item, row[0]))), "Derived symbols have no duplicate fields under the Main BNS selector");
        const extra = groups("extras");
        verify(!extra.some(owner => owner.categoryId === "space_group_magn_symbols"), "The magnetic symbol readouts appear only on Info");
        const symbols = group("space_group_magn_symbols", "info");
        verify(waitForPolish(symbols), "Info builds the magnetic symbol readouts before discovery");
        for (const row of fields) {
            const matching = Render.descendants(symbols).filter(item => item.visible && identifies(item, row[0]));
            compare(matching.length, 1, "The Info symbol group displays each independently witnessed field once");
            const control = field(symbols, row[0], row[1]);
            compare(value(control), row[2], "Derived symbols agree with the independently authored ISODISTORT file");
            readOnly(control);
        }
    }
    function test_i_parent_is_always_on_extra() {
        openInput("magnetic");
        const main = group("space_group_magn");
        verify(!Render.descendants(main).some(item => item.visible && String(item.uid || "").startsWith("parent_space_group.")), "Main has no duplicate parent row below the BNS selector");
        verify(!groups("extras").some(owner => owner.categoryId === "parent_space_group"), "Extra does not repeat the Info parent group");
        const parent = group("parent_space_group", "info");
        compare(value(field(parent, ".it_number", "IT number")), "62", "An absent parent defaults to the magnetic group's own space group even when both groups agree");
        verify(/P\s*n\s*m\s*a/.test(value(field(parent, ".name_h_m_alt", "Name H-M alt"))), "The always-present Info parent heading shows Pnma");
    }
    function test_j_sites_show_the_published_wyckoff_positions_and_fit_freedom() {
        openInput("magnetic");
        const expected = [["Co1_1", "4a", [false, false, false]], ["Co2_1", "4c", [true, false, true]], ["Si_1", "4c", [true, false, true]], ["O1_1", "4c", [true, false, true]], ["O2_1", "4c", [true, false, true]], ["O3_1", "8d", [true, true, true]]];
        const table = findChild(group("atom_site"), "atomSites.list");
        verify(table && table.count === expected.length, "The app renders all independently published CoSiO sites");
        for (let index = 0; index < expected.length; ++index) {
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(index);
            verify(row, "Each independently published site row is reachable");
            compare(findChild(row, "atomSite.label." + index).value, expected[index][0], "The displayed site identity matches ISODISTORT");
            const wyckoff = findChild(row, "atomSite.wyckoffLetter." + index);
            verify(wyckoff && wyckoff.displayText.replace(/\s/g, "") === expected[index][1], "The visible Wyckoff field shows the ISODISTORT multiplicity and letter");
            for (let axis = 0; axis < 3; ++axis) {
                const cell = findChild(row, "atomSite.fract" + "XYZ"[axis] + "." + index);
                verify(cell && cell.item, "Every displayed coordinate refers to its real parameter");
                compare(cell.item.fittable, expected[index][2][axis], "The magnetic table leaves exactly the published positional degrees of freedom fittable");
            }
        }
    }

    function selectedFamilies() {
        return Array.from(Session.project.currentStructure.modeFamilies).sort();
    }

    function checkFamilyTables(expected) {
        compare(selectedFamilies(), [...expected].sort(), "The structure reports exactly the enabled family tokens");
        const visible = groups("extras").concat(groups("basic"));
        verify(!visible.some(item => item.categoryId === "iso_mode_type"), "The dictionary categories contain no duplicate mode family controls");
        for (const token of Object.keys(familyCategories)) {
            const category = "iso_" + familyCategories[token] + "mode";
            const enabled = expected.includes(token);
            compare(visible.filter(item => item.categoryId === category).length, enabled ? 1 : 0, "The rendered mode table is present exactly when its family is selected");
            compare(modeRows().some(row => row.category === category), enabled, "Analysis exposes amplitudes exactly for the selected families");
        }
    }

    function checkHeldRotationTable(displacementSelected) {
        const visible = groups("extras").concat(groups("basic"));
        compare(visible.filter(item => item.categoryId === "iso_rotationalmode").length, displacementSelected ? 1 : 0, "The held rotation table follows the selected displacement family");
        if (!displacementSelected)
            return;
        const table = findChild(group("iso_rotationalmode", "basic", false), "rotationalModes.list");
        verify(table, "The selected displacement family shows the held rotational rows");
        compare(table.count, rotationValues.length, "The table has exactly the captured rotational rows");
        for (let i = 0; i < rotationValues.length; ++i) {
            table.positionViewAtIndex(i, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(i);
            const value = findChild(row, "rotationalMode.value." + i);
            verify(value && value.visible, "The common mode table renders each held rotational amplitude");
            compare(Number(value.text), rotationValues[i], "The visible signed rotational value matches ISODISTORT");
            verify(value.readOnly && !value.clickOpensMenu && !value.activeFocusOnTab && !Render.descendants(row).some(item => item.checkable), "The shared amplitude cell leaves held rotations read-only with no popup or Free checkbox");
        }
    }

    function setFamilyList(expected) {
        const refusal = Session.project.currentStructure.setModeFamilies(expected);
        compare(refusal, "", "The popup model accepts the complete family list. " + refusal);
        tryVerify(() => JSON.stringify(selectedFamilies()) === JSON.stringify([...expected].sort()), 2000, "One family-list edit publishes the whole selection");
    }

    function applyFamilies(expected) {
        setFamilyList(expected);
        checkFamilyTables(expected);
    }

    function modeState() {
        return [selectedFamilies(), modeRows().map(row => [row.path, row.parameter.value, row.parameter.free, String(row.parameter.uncertainty)]).sort(), Session.project.currentStructure.text.text];
    }

    function checkRefusal(requested, reason) {
        const before = modeState();
        const canUndo = Session.project.canUndo;
        const refusal = Session.project.currentStructure.setModeFamilies(requested);
        verify(reason.test(refusal), "The family-list refusal identifies its cause. " + refusal);
        compare(modeState(), before, "Refusal preserves the selection, basis, values, Free flags and uncertainties");
        compare(Session.project.canUndo, canUndo, "A refused list adds no Undo entry");
    }

    function modeRows() {
        const owner = Session.project.currentStructure.name;
        return Probe.rows(Session.project.parameters).filter(row => row.blockKind === "structure" && row.blockName === owner && /^iso_(magnetic|displacive|occupancy|strain)mode$/.test(row.category));
    }

    function checkModesCell(expected) {
        const cell = structureCell("modes");
        tryVerify(() => JSON.stringify(Array.from(cell.checkedTokens).sort()) === JSON.stringify([...expected].sort()), 2000, "The Modes cell shows the selected families");
    }

    function structureModeGroup(category) {
        const owner = group(category, "basic", false);
        const visible = Render.descendants(owner).filter(item => item.visible);
        verify(!visible.some(item => /\.free\.\d+$/.test(item.objectName) || item.text === "Free"), "Structure leaves the individual mode Free checkboxes to Analysis");
        verify(!visible.some(item => item.objectName.startsWith("symmetryModes.species.") || item.text === "Fit modes moving"),
               "Structure has no bulk species fitting controls");
        return owner;
    }

    function structureAmplitude(kind, tableName, cellPrefix, number) {
        const owner = structureModeGroup("iso_" + kind + "mode");
        const table = findChild(owner, tableName);
        verify(table && table.visible && table.sourceModel, "Structure exposes the shared " + kind + " mode table");
        const indices = Array.from({
            length: table.count
        }, (_, i) => i).filter(i => table.sourceModel.text(i, "modeNumber") === String(number));
        compare(indices.length, 1, "The shared mode table has one row for the published " + kind + " mode number");
        const index = indices[0];
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        let cell;
        tryVerify(() => {
            cell = Ui.find(table, cellPrefix + ".amplitude." + index, true);
            return cell && cell.enabled && cell.item && !cell.locked;
        }, 2000, "The numbered " + kind + " mode has a live amplitude editor");
        Ui.scrollIntoView(cell);
        tryVerify(() => Ui.exposed(cell), 2000, "The numbered " + kind + " amplitude editor is reachable");
    }

    function checkMagneticRowsUseIndividualFreeFlags(numbers) {
        const owner = structureModeGroup("iso_magneticmode");
        const model = findChild(owner, "symmetryModes.list").sourceModel;
        for (const member of ["species", "speciesFree", "setSpeciesFree"])
            compare(typeof model[member], "undefined", "The magnetic mode model has no bulk species API: " + member);

        Ui.click(test, Probe, app, "appBar.tab.analysis", true);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        Ui.expandGroup(test, Probe, app, "group.parameters");
        const table = Ui.control(Probe, app, "parameters.list");
        verify(table && table.sourceModel, "Analysis exposes the real parameter table for individual mode changes");
        const magnetic = modeRows().filter(row => row.category === "iso_magneticmode");
        const freePaths = () => modeRows().filter(row => row.parameter.free).map(row => row.path).sort();
        for (const number of numbers) {
            const row = magnetic.find(item => item.path.endsWith("[" + number + "].value"));
            verify(row && row.parameter.fittable, "Analysis exposes each independently numbered magnetic amplitude");
            const before = freePaths();
            const wasFree = row.parameter.free;
            const value = row.parameter.value;
            press(analysisCell(table, row.path, "free"), false);
            tryCompare(row.parameter, "free", !wasFree, 2000, "One row's Free checkbox changes that amplitude");
            const changed = wasFree ? before.filter(path => path !== row.path) : before.concat(row.path).sort();
            compare(freePaths(), changed, "Changing one row preserves every other mode flag");
            compare(row.parameter.value, value, "Changing the Free flag preserves the amplitude");
            press(analysisCell(table, row.path, "free"), false);
            tryCompare(row.parameter, "free", wasFree, 2000, "The same row restores its original Free flag");
            compare(freePaths(), before, "Restoring one row preserves every original mode flag");
        }
        Ui.click(test, Probe, app, "appBar.tab.structure", true);
    }

    function toggleStructureFamily(token, enabled) {
        const menu = openCellMenu(structureCell("modes"));
        toggleFamily(menu, token, enabled);
        closeModesMenu(menu);
    }

    function analysisCell(table, path, column) {
        const index = Probe.rows(table.sourceModel).findIndex(row => row.path === path);
        verify(index >= 0, "The captured amplitude has a row in the rendered Analysis table");
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        let cell;
        tryVerify(() => {
            cell = Ui.find(table, "parameters." + column + "." + index, true);
            return cell !== null;
        }, 2000, "The selected Analysis amplitude exposes its actual " + column + " cell");
        return cell;
    }

    function exerciseAnalysisAmplitude(parameters, table, kind, number, expected, familySize) {
        const family = modeRows().filter(row => row.category === "iso_" + kind + "mode");
        compare(family.length, familySize, "Analysis exposes all captured " + kind + " amplitudes");
        const row = family.find(candidate => candidate.path.endsWith("[" + number + "].value"));
        verify(row && row.parameter.fittable, "The independently numbered amplitude is fittable");
        const item = row.parameter;
        fuzzyCompare(item.value, expected, 1e-8, "Analysis starts at the signed external amplitude");
        const siblings = () => modeRows().filter(other => other.path !== row.path).map(other => [other.path, other.parameter.value, other.parameter.free]).sort();
        const unchanged = siblings();
        const before = item.value;

        const valueCell = analysisCell(table, row.path, "value");
        Ui.scrollIntoView(valueCell);
        valueCell.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(parameters, "selected", item, 2000, "Focusing the value editor selects the expected amplitude");
        compare(item.free, false, "The captured Analysis amplitude starts fixed");
        press(analysisCell(table, row.path, "free"), false);
        tryCompare(item, "free", true, 2000, "The actual Analysis checkbox frees only the selected amplitude");
        compare(item.value, before, "Free preserves the selected numerical value");
        compare(siblings(), unchanged, "Free preserves every other mode value and flag");

        const slider = Ui.control(Probe, app, "parameters.slider");
        verify(slider && slider.enabled, "The selected Analysis amplitude enables the actual slider");
        Ui.scrollIntoView(slider);
        verify(Ui.exposed(slider), "The Analysis slider is exposed for pointer input");
        const from = slider.leftPadding + slider.availableWidth * slider.visualPosition;
        const to = slider.leftPadding + slider.availableWidth * 0.62;
        mouseDrag(slider, from, slider.height / 2, to - from, 0);
        tryVerify(() => Math.abs(item.value - before) > 1e-6, 2000, "Dragging the actual Analysis slider changes the selected amplitude");
        compare(item.free, true, "Slider input preserves the selected Free flag");
        compare(siblings(), unchanged, "Slider input preserves every other mode value and flag");

        const moved = item.value;
        press(analysisCell(table, row.path, "free"), false);
        tryCompare(item, "free", false, 2000, "The same Analysis checkbox fixes the adjusted amplitude");
        compare(item.value, moved, "Fix preserves the adjusted value");
        compare(siblings(), unchanged, "Fix preserves every other mode value and flag");
    }

    function analysisAmplitudes(witnesses) {
        Ui.click(test, Probe, app, "appBar.tab.analysis", true);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        Ui.expandGroup(test, Probe, app, "group.parameters");
        const parameters = Ui.control(Probe, app, "group.parameters");
        const table = Ui.control(Probe, app, "parameters.list");
        verify(parameters && table && table.sourceModel, "Analysis exposes its production parameter table");
        for (const witness of witnesses)
            exerciseAnalysisAmplitude(parameters, table, ...witness);
    }

    function test_displacive_amplitude_shows_slider_and_table_precision() {
        openInput("mixed");
        selectStructure(mixedChild);
        const row = modeRows().find(candidate => candidate.category === "iso_displacivemode" &&
                                    candidate.path.endsWith("[3].value"));
        verify(row && row.parameter.fittable, "The authored witness addresses a live displacive mode");
        const item = row.parameter;
        item.value = 0.0123456789;
        tryVerify(() => item.value === 0.0123456789 && item.uncertainty === 0, 3000,
                  "The mode holds the authored value with no positive uncertainty");
        Ui.click(test, Probe, app, "appBar.tab.analysis", true);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        Ui.expandGroup(test, Probe, app, "group.parameters");
        const parameters = Ui.control(Probe, app, "group.parameters");
        const table = Ui.control(Probe, app, "parameters.list");
        const valueCell = analysisCell(table, row.path, "value");
        Ui.scrollIntoView(valueCell);
        valueCell.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(parameters, "selected", item, 3000, "The Analysis slider selects the same mode as the table");
        const slider = Ui.control(Probe, app, "parameters.slider");
        verify(slider && slider.enabled, "The selected amplitude has a live Analysis slider");
        compare(valueCell.text, "0.0123456789", "Keyboard focus exposes the exact editable amplitude");
        slider.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(valueCell, "activeFocus", false, 2000, "The table is back in its display state");
        compare(parameters.selected, item, "Leaving the value editor preserves the selected amplitude");
        tryCompare(analysisCell(table, row.path, "value"), "text", "0.01235", 3000,
                   "The mode's table keeps its independent five-decimal rule");
        Ui.scrollIntoView(slider);
        const point = Ui.clickPoint(slider);
        verify(point && TooltipClock.movePointer(slider, point.x, point.y),
               "The native pointer reaches the visible Analysis slider");
        tryVerify(() => SettingsProof.tooltipObjects(slider).some(tip =>
            TooltipClock.isTooltip(tip) && tip.visible && tip.opacity > 0 && tip.text === "0.0123457"),
            3000, "The visible slider tooltip shows the independently expected six significant digits");
    }

    function saveHeldRotations() {
        const saved = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "held-rotations");
        verify(Session.saveAs(saved), "The app writes the structure and its held rotations to disk. " + Session.lastError);
        const path = "structures/" + Session.project.currentStructure.name + ".edi";
        verify(SettingsProof.fileFacts(saved, path).bytes > 0, "The saved project contains the current child file");
        const lines = SettingsProof.text(saved, path).split(/\r?\n/);
        const header = lines.findIndex(line => /^_iso_rotationalmode[_.]value$/i.test(line.trim()));
        verify(header >= 0, "The saved file retains its held rotational amplitude loop");
        for (let i = 0; i < rotationValues.length; ++i) {
            const row = lines[header + i + 1].trim().split(/\s+/);
            compare(Number(row[0]), i + 1, "The file preserves the captured rotational mode ID");
            compare(Number(row[row.length - 1]), rotationValues[i], "The saved Atom-based file retains the held signed rotational value");
        }
        verify(!/^\s*\d+\s/.test(lines[header + rotationValues.length + 1]), "The saved rotational amplitude loop contains exactly the captured rows");
        return saved;
    }

    function test_k_rotational_import_holds_signed_file_rows() {
        openInput("rotational-only");
        checkModesCell([]);
        checkFamilyTables([]);
        checkHeldRotationTable(false);
        verify(!Probe.rows(Session.project.parameters).some(row => row.category === "iso_rotationalmode" && row.parameter.fittable), "Held rotations have no fittable Analysis row");
        const saved = saveHeldRotations();
        Session.closeProject();
        openProject(saved);
        checkFamilyTables([]);
        checkHeldRotationTable(false);
        saveHeldRotations();

        const cell = structureCell("modes");
        compare(Array.from(cell.checkedTokens), [], "Held rotations leave the Structures row with no selected family");
        const menu = openCellMenu(cell);
        for (const token of ["displ", "occ", "strain", "mag"])
            compare(menuOption(menu, token).checked, false, "The Modes popup leaves each fitting family unchecked");
        verify(!menuOption(menu, "mag").enabled, "A crystal structure cannot enable magnetic modes from the Modes popup");
        closeModesMenu(menu);
        checkSidebarHasNoModeTypes();
    }

    function test_l_mixed_file_import_sets_families_and_analysis_controls() {
        openInput("mixed");
        selectStructure(mixedChild);
        const families = ["displ", "occ", "strain"];
        checkModesCell(families);
        checkFamilyTables(families);
        checkHeldRotationTable(true);
        const saved = saveHeldRotations();
        const header = SettingsProof.text(saved, "structures/" + mixedChild + ".edi").split(/\r?\n/).find(line => line.startsWith("_edi_structure.mode_families"));
        verify(header, "Save writes the family list in the agreed structure item");
        compare(header.slice("_edi_structure.mode_families".length).match(/[a-z]+/g).sort(), ["displ", "occ", "strain"], "Save writes the exact short family tokens");

        for (let index = 0; index < families.length; ++index) {
            toggleStructureFamily(families[index], false);
            checkFamilyTables(families.slice(index + 1));
        }
        checkHeldRotationTable(false);
        checkModesCell([]);

        Session.closeProject();
        openProject(saved);
        selectStructure("spectator");
        checkFamilyTables([]);
        selectStructure(mixedChild);
        checkFamilyTables(["displ", "occ", "strain"]);

        const cell = structureCell("modes");
        compare(Array.from(cell.checkedTokens).sort(), families, "The reopened Structures row shows all three imported families");
        const menu = openCellMenu(cell);
        for (const token of families) {
            toggleFamily(menu, token, false);
            toggleFamily(menu, token, true);
        }
        closeModesMenu(menu);
        checkFamilyTables(families);
        checkHeldRotationTable(true);
        // ISODISTORT supplies the signed amplitude, ID and size for each imported family.
        const witnesses = [["displacive", 3, -.014, 11], ["occupancy", 3, -.014, 6], ["strain", 1, .030, 3]];
        for (const witness of witnesses)
            structureModeGroup("iso_" + witness[0] + "mode");
        analysisAmplitudes(witnesses);
    }

    function checkPublishedMagneticModeRows() {
        const owner = group("iso_magneticmode", "basic", false);
        const table = findChild(owner, "symmetryModes.list");
        verify(table, "The Magnetic modes group has a rendered table");
        // Source: cosio-nonzero-algebraic.mcif, the four rows in its magnetic mode loop.
        const modes = [["Ag_1(a)", "Co1", "a"], ["Ag_2(a)", "Co1", "a"], ["Ag_3(a)", "Co1", "a"], ["A'(a)", "Co2", "c"]];
        compare(table.count, modes.length, "Each declared mode has one numbered row, with no extra irrep rows");
        for (let index = 0; index < modes.length; ++index) {
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(index);
            verify(row, "Each declared magnetic mode is reachable in the rendered table");
            compare(row.modeNumber, String(index + 1), "Each rendered magnetic row retains its published mode number");
            const [mode, site, wyckoff] = modes[index];
            compare(findChild(row, "symmetryMode.name." + index).text, mode, "The Mode column displays the short label from the captured row");
            const displayed = Render.texts(row).map(item => item.text);
            verify(displayed.includes(site) && displayed.includes(wyckoff), "The same row splits the captured site and Wyckoff letter into their own cells");
            const irrep = findChild(row, "symmetryMode.irrep." + index);
            verify(irrep, "Each rendered mode has an Irrep cell");
            compare(irrep.text, "mΓ1⁺(a)", "The Irrep column retains the captured order-parameter direction");
            compare(irrep.ToolTip.text, "Total amplitude: 2.5", "The Irrep tooltip gives the norm of the captured 1.5 and 2 amplitudes");
        }
        compare(Render.descendants(owner).filter(item => item.visible && item.text === "Parent: Pnma").length, 1, "The parent group appears once for the complete family");
        const headers = Render.texts(table.headerItem).map(item => item.text);
        verify(headers.includes("k"), "The k column stays visible for a single propagation vector");
        verify(headers.includes("WP"), "The Wyckoff column uses the WP heading from Atom sites");
        verify(!headers.includes("Type"), "The Magnetic modes table has no Type column");
    }

    function test_m_magnetic_family_uses_analysis_and_one_undo() {
        openInput("magnetic-only");
        checkModesCell(["mag"]);
        checkFamilyTables(["mag"]);
        const magnetic = modeRows().filter(row => row.category === "iso_magneticmode");
        compare(magnetic.length, 4, "The imported cobalt family retains all four mode parameters");
        verify(magnetic.every(row => !row.parameter.free), "The imported cobalt modes start fixed");
        checkMagneticRowsUseIndividualFreeFlags([1, 2, 3, 4]);
        checkPublishedMagneticModeRows();
        analysisAmplitudes([["magnetic", 2, 1.5, 4]]);
        Ui.click(test, Probe, app, "appBar.tab.structure", true);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        const moved = modeState();
        toggleStructureFamily("mag", false);
        checkFamilyTables([]);
        checkModesCell([]);
        const pane = Ui.selectSidebarTab(test, Ui.page(app), "basic");
        verify(!Ui.find(pane, "group.iso_magneticmode", true), "The Atom-based magnetic family hides its amplitude table");
        Session.project.undo();
        checkFamilyTables(["mag"]);
        compare(modeState(), moved, "One Undo restores the adjusted magnetic amplitude and complete basis");
        toggleStructureFamily("mag", false);
        checkFamilyTables([]);
        const cleared = modeState();
        toggleStructureFamily("mag", true);
        checkFamilyTables(["mag"]);
        checkModesCell(["mag"]);
        structureAmplitude("magnetic", "symmetryModes.list", "symmetryMode", 2);
        compare(modeRows().filter(row => row.category === "iso_magneticmode").length, 4, "Restoring Magnetic restores each cobalt amplitude to Analysis");
        Session.project.undo();
        checkFamilyTables([]);
        compare(modeState(), cleared, "One Undo of activation restores the per-atom moment representation");
    }

    function selectStructure(name) {
        const project = Session.project;
        const index = project.structureIndex(name);
        verify(index >= 0, "The project contains the independently named structure " + name);
        project.currentStructureIndex = index;
        tryCompare(project.currentStructure, "name", name, 2000, "The app selects the requested structure");
    }

    function test_n_magnetic_conversion_preserves_displacive_modes() {
        openInput("wish");
        selectStructure("Ho2BaCuO5");
        checkModesCell(["displ", "mag"]);
        structureAmplitude("magnetic", "symmetryModes.list", "symmetryMode", 2);
        structureAmplitude("displacive", "distortionModes.displacive.list", "distortionMode.displacive", 1);
        checkMagneticRowsUseIndividualFreeFlags([7, 8, 9, 12, 17, 18]);
        const displacive = () => modeRows().filter(row => row.category === "iso_displacivemode").map(row => [row.path, row.parameter.value, row.parameter.free]).sort();
        const before = displacive();

        toggleStructureFamily("mag", false);
        checkModesCell(["displ"]);
        compare(displacive(), before, "Changing Magnetic preserves every displacive amplitude and flag");
        const pane = Ui.selectSidebarTab(test, Ui.page(app), "basic");
        verify(!Ui.find(pane, "group.iso_magneticmode", true), "The Atom-based magnetic family has no visible mode table");
        verify(!Render.descendants(pane).some(item => item.visible && Ui.inPane(item) && item.objectName.startsWith("symmetryMode.amplitude.")), "The mixed structure has no reachable magnetic amplitude after conversion");
        structureAmplitude("displacive", "distortionModes.displacive.list", "distortionMode.displacive", 1);
    }

    function test_n_mixed_modes_reopen_held_rotations() {
        openInput("mixed");
        selectStructure(mixedChild);
        const before = modeState();
        applyFamilies([]);
        checkHeldRotationTable(false);
        Session.project.undo();
        checkFamilyTables(["displ", "occ", "strain"]);
        compare(modeState(), before, "Undo restores all three signed imported families and their fixed rotations");
        checkHeldRotationTable(true);
        applyFamilies([]);
        const saved = saveHeldRotations();
        Session.closeProject();
        openProject(saved);
        selectStructure(mixedChild);
        checkFamilyTables([]);
        checkHeldRotationTable(false);
        saveHeldRotations();
        applyFamilies(["displ", "occ", "strain"]);
        checkHeldRotationTable(true);
        saveHeldRotations();
    }

    function test_o_parent_record_converts_all_families() {
        openInput("parent-record");
        checkFamilyTables([]);
        const atom = modeState();
        applyFamilies(["displ", "occ", "strain"]);
        const sizes = {
            displacive: 6,
            occupancy: 2,
            strain: 6
        };
        for (const kind of Object.keys(sizes))
            compare(modeRows().filter(row => row.category === "iso_" + kind + "mode").length, sizes[kind], "The embedded cubic parent supplies every independent amplitude");
        const cell = Math.sqrt((4.1 * 4.1 + 4.0 * 4.0 + 3.9 * 3.9) / 3);
        const diagonal = [4.1 / cell - 1, 4.0 / cell - 1, 3.9 / cell - 1];
        // Cubic strain has two unit traceless diagonal directions and one trace.
        const signed = [[1, (2 * diagonal[0] - diagonal[1] - diagonal[2]) / Math.sqrt(6)], [2, (diagonal[1] - diagonal[2]) / Math.sqrt(2)], [6, (diagonal[0] + diagonal[1] + diagonal[2]) / Math.sqrt(3)]];
        for (const [id, expected] of signed) {
            const row = modeRows().find(candidate => candidate.path.endsWith("iso_strainmode[" + id + "].value"));
            verify(row, "The selected cubic strain has its numbered Analysis identity");
            fuzzyCompare(row.parameter.value, expected, 1e-8, "Signed strain follows the independent cubic metric projection");
        }
        Session.project.undo();
        checkFamilyTables([]);
        compare(modeState(), atom, "One Undo restores the atom description after simultaneous activation");
    }

    function test_p_each_family_set_and_clear_has_one_undo() {
        openInput("parent-record");
        for (const family of ["displ", "occ", "strain"]) {
            const atom = modeState();
            applyFamilies([family]);
            Session.project.undo();
            checkFamilyTables([]);
            compare(modeState(), atom, "One Undo of a single-family activation restores its atom parameters");
            applyFamilies([family]);
            const active = modeState();
            applyFamilies([]);
            Session.project.undo();
            checkFamilyTables([family]);
            compare(modeState(), active, "One Undo of clearing restores the exact active family basis and amplitudes");
            applyFamilies([]);
        }
    }

    function test_q_invalid_family_selection_preserves_the_previous_edit() {
        openInput("parent-record");
        const atom = modeState();
        applyFamilies(["occ"]);
        checkRefusal(["unknown-mode-token"], /unknown|unsupported/i);
        checkRefusal(["mag"], /magnetic.*structure/i);
        Session.project.undo();
        checkFamilyTables([]);
        compare(modeState(), atom, "One Undo still reaches the preceding successful selection");
    }

    function test_r_no_modes_refuses_a_mixed_list_atomically() {
        openInput("no-displacement");
        const atom = modeState();
        applyFamilies(["occ"]);
        checkRefusal(["displ"], /no.*displac/i);
        Session.project.undo();
        checkFamilyTables([]);
        compare(modeState(), atom, "One Undo of the prior selection confirms the refused list wrote no history");
    }

    function test_s_created_general_site_is_its_own_reference() {
        openInput("crystal");
        acceptCreateStructure();
        const created = Session.project.currentStructure;
        const index = Probe.rows(created.atomSites).length;
        created.atomSites.append();
        compare(Probe.rows(created.atomSites).length, index + 1, "Create appends one general-position site after the fixed seed");
        const site = () => Probe.rows(Session.project.currentStructure.atomSites)[index];
        site().fractX.value = .173;
        tryCompare(site().fractX, "value", .173, 2000, "The appended site accepts the authored x coordinate");
        site().fractY.value = .311;
        tryCompare(site().fractY, "value", .311, 2000, "The appended site accepts the authored y coordinate");
        site().fractZ.value = .427;
        tryCompare(site().fractZ, "value", .427, 2000, "The appended site accepts the authored z coordinate");
        const phase = created.name;
        const links = Session.project.currentExperiment.linkedStructures;
        const link = links.count;
        links.append();
        tryCompare(links, "count", link + 1, 2000, "The experiment gains a link for the created structure");
        if (Probe.rows(links)[link].structureId !== phase)
            verify(links.setStructureId(link, phase), "The new link takes the created structure");
        tryVerify(() => Probe.rows(links).some(row => row.structureId === phase && row.enabled),
                  3000, "The created site belongs to an enabled phase before Analysis lists its amplitudes");
        const tokens = ["displ", "occ", "strain"];
        applyFamilies(tokens);
        applyFamilies([]);
        const saved = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "created-reference");
        verify(Session.saveAs(saved), "The authored structure saves after clearing its families");
        Session.closeProject();
        openProject(saved);
        selectStructure(phase);
        checkFamilyTables([]);
        applyFamilies(tokens);
        for (const [axis, expected] of [["X", .173], ["Y", .311], ["Z", .427]])
            fuzzyCompare(site()["fract" + axis].value, expected, 1e-8, "Reactivation preserves every authored coordinate on the appended site");
    }

    function test_t_structure_text_admits_saved_family_metadata() {
        openInput("parent-record");
        applyFamilies(["displ", "occ", "strain"]);
        const structure = Session.project.currentStructure;
        const item = /^(_edi_structure\.mode_families)[ \t]+.*$/mi;
        let edited = structure.text.text;
        verify(item.test(edited), "The real structure Text view publishes the saved family key");
        edited = edited.replace(item, "$1 occ");
        compare(Session.project.applyText(structure.text.file, edited), "", "Production Text Apply accepts the explicit family item alongside the retained ISO loops");
        checkFamilyTables(["occ"]);

        const retained = Session.project.currentStructure;
        const before = retained.cell.lengthA.value;
        const record = /^(_cell\.length_a)[ \t]+.*$/mi;
        edited = retained.text.text;
        verify(record.test(edited) && item.test(edited), "A normal structure Text edit retains its mode metadata");
        edited = edited.replace(record, "$1 " + (before + .02));
        compare(Session.project.applyText(retained.text.file, edited), "", "Production Text Apply admits a scientific structure edit with its mode key present");
        fuzzyCompare(Session.project.currentStructure.cell.lengthA.value, before + .02, 1e-8, "Text Apply installs the independent length change");
        checkFamilyTables(["occ"]);
        const unexpected = Session.project.currentStructure.text.text + "\n_unknown_category.value 17\n";
        verify(Session.project.applyText(retained.text.file, unexpected) !== "", "Admitting the family item leaves ordinary unknown-category refusal in force");

        Session.closeProject();
        openInput("mixed");
        selectStructure(mixedChild);
        const archival = Session.project.currentStructure;
        const original = archival.text.text;
        const refused = Session.project.applyText(archival.text.file, original.replace(item, "$1 occ"));
        verify(/occupancy.*outside.*admissible range/i.test(refused), "The archival CoSiO occupancies still trigger the ordinary warning and refusal");
        compare(Session.project.currentStructure.text.text, original, "Refused Text leaves the archival structure and family metadata intact");
    }

    function textInverseFixture() {
        openInput("parent-record");
        applyFamilies(["occ", "strain"]);
        const item = /^(_edi_structure\.mode_families)[ \t]+.*$/mi;
        const occurrence = () => modeRows().find(row => row.path.endsWith("iso_occupancymode[1].value"));
        const signed = -.0235;
        verify(occurrence(), "The independent parent supplies the named occupancy coefficient");
        occurrence().parameter.value = signed;
        tryCompare(occurrence().parameter, "value", signed, 2000, "The active occupancy coefficient accepts the signed edit");
        return {item, occurrence, signed};
    }

    function test_u_text_family_inverse_retains_signed_amplitude() {
        const {item, occurrence, signed} = textInverseFixture();
        const edited = Session.project.currentStructure.text;
        compare(Session.project.applyText(edited.file, edited.text.replace(item, "$1 strain")), "", "Text suspends only occupancy on the unchanged authored reference");
        checkFamilyTables(["strain"]);
        applyFamilies(["occ", "strain"]);
        fuzzyCompare(occurrence().parameter.value, signed, 1e-10, "The live selector resumes the signed coefficient after Text suspension");
    }

    function test_v_text_resumes_held_reference_with_one_undo() {
        const {item, occurrence, signed} = textInverseFixture();
        applyFamilies(["strain"]);
        const held = Session.project.currentStructure.text;
        verify(held.text.includes("_edi_structure.mode_reference"), "The suspended file carries its authored reference signature");
        const before = modeState();
        compare(Session.project.applyText(held.file, held.text.replace(item, "$1 'occ strain'")), "", "Text resumes occupancy while consuming the held reference without an unread warning");
        checkFamilyTables(["occ", "strain"]);
        fuzzyCompare(occurrence().parameter.value, signed, 1e-10, "Text resumes the same signed coefficient on the unchanged reference");
        Session.project.undo();
        checkFamilyTables(["strain"]);
        compare(modeState(), before, "One Edit Undo restores the suspended state, basis and sibling");
    }

    function test_text_mode_coordinate_distinguishes_uncertainty_from_retyping_data() {
        return [{tag: "uncertainty-only", retype: false}, {tag: "retyped-number", retype: true}];
    }

    function test_text_mode_coordinate_distinguishes_uncertainty_from_retyping(data) {
        const location = copyInput("parent-record");
        const file = "structures/cosio.edi";
        const source = SettingsProof.text(location, file);
        const row = /^C1 C 0\.02 /m;
        verify(row.test(source), "The native fixture has the authored carbon coordinate");
        verify(SettingsProof.write(location, file,
                                    source.replace(row, "C1 C 0.123456789(1300000) ")),
               "The fixture receives an exact live coordinate with a positive uncertainty");
        verify(Session.openProject(location), "The mode-bearing project opens");
        Session.project.suRule = "iucr_99";
        setFamilyList(["strain"]);
        verify(modeRows().some(item => item.path.includes("iso_strainmode")),
               "The Text edit reaches a structure with live mode geometry");
        const coordinate = () => Probe.rows(Session.project.currentStructure.atomSites)
                               .find(site => site.label === "C1").fractX;
        coordinate().free = true;
        verify(coordinate().free, "The active strain family leaves this coordinate independently editable");
        const replaceCoordinate = (text, replacement) => {
            const token = FileSpelling.values(text, "_atom_site.fract_x")[0];
            const target = /^C1[ \t].*$/m;
            const record = text.match(target);
            verify(record && record[0].split(/\s+/).includes(token),
                   "The named carbon row owns the token to be edited");
            return text.replace(target, record[0].replace(token, replacement));
        };

        // Activate the modes before entering the independent coordinate's uncertainty.
        // Activating a family can otherwise clear old fit uncertainties in its input model.
        const initial = Session.project.currentStructure.text;
        compare(Session.project.applyText(initial.file, replaceCoordinate(initial.text, "0.123456789(1300000)")),
                "", "The real Text Apply installs the exact coordinate with its independent uncertainty");
        compare([coordinate().value, coordinate().free, coordinate().uncertainty],
                [0.123456789, true, 0.0013],
                "The active structure still holds the exact authored number and uncertainty");

        const view = Session.project.currentStructure.text;
        compare(FileSpelling.values(view.text, "_atom_site.fract_x")[0], "0.1235(13)",
                "The Text tab shows the carbon coordinate rounded by its s.u.");
        const replacement = data.retype ? "0.12350(130)" : "0.1235(24)";
        compare(Session.project.applyText(view.file, replaceCoordinate(view.text, replacement)),
                "", "The real Text Apply accepts the edit");
        compare(coordinate().value, data.retype ? 0.1235 : 0.123456789,
                "Only retyping the mantissa replaces the live coordinate with the printed number");
        if (!data.retype)
            compare(coordinate().uncertainty, 0.0024,
                    "The uncertainty-only edit installs the new bracket without moving the coordinate");
    }

    function test_editing_one_moment_axis_keeps_the_other_axis_exact() {
        const location = copyInput("text-parent-record");
        const file = "structures/cosio.edi";
        const source = SettingsProof.repoText("tests/fixtures/magnetic_form_factors/form-factor-ions.edi");
        const row = /^Ho1 0 2 0$/m;
        verify(row.test(source), "The authored P1 structure supplies the independent Ho1 axes");
        verify(SettingsProof.write(location, file, source.replace(row, "Ho1 0 0.123456789 0")),
               "The project receives an exact fixed Y alongside untouched zero X and Z");
        verify(Session.openProject(location), "The project opens with the independent moment");
        const model = Session.project.currentStructure.atomSiteMoments;
        const site = Array.from({length: model.count}, (_, i) => model.text(i, "label")).indexOf("Ho1");
        verify(site >= 0, "The production moment model has the Ho1 row");
        const components = () => model.components(site, "crystal_axes").slice(0, 3);
        compare(components(), [0, 0.123456789, 0], "The three live axes start at their authored values");
        // Exercise the same numeric commit handler that receives typed input from the moment cell.
        compare(model.setComponent(site, "crystal_axes", 0, 0.25), "",
                "The X edit is accepted by the moment model");
        const live = components();
        SaveOutcome.verifySave(test, Session, () => Session.save(), "The edited moment saves normally");
        const written = SettingsProof.text(location, file);
        compare([live, ...["x", "y", "z"].map(axis =>
                    FileSpelling.values(written, "_atom_site_moment.crystalaxis_" + axis)[0])],
                [[0.25, 0.123456789, 0], "0.25", "0.123456789", "0"],
                "Editing X leaves Y exact both in the live moment and on disk");
    }

    function test_w_text_admits_fixed_cell_uncertainty_companions() {
        const project = copyInput("text-parent-record");
        verify(Session.openProject(project), "The rendered application opens the authored structure-only reference");
        tryVerify(() => Session.project.currentStructure !== null, 3000, "Text Apply has a selected structure");
        setFamilyList(["strain"]);
        const coefficient = () => modeRows().find(row => row.path.endsWith("iso_strainmode[1].value")).parameter;
        const signed = -.0125;
        coefficient().value = signed;
        tryCompare(coefficient(), "value", signed, 2000, "The active strain accepts a signed coefficient");
        setFamilyList([]);
        compare(modeRows().length, 0, "Suspending strain removes its live analysis rows before the Text edit");

        const currentText = () => Session.project.currentStructure.text;
        const before = currentText().text;
        const records = [["length_a", "lengthA", .03125], ["length_b", "lengthB", 0], ["length_c", "lengthC", 0], ["angle_alpha", "angleAlpha", 0], ["angle_beta", "angleBeta", 0], ["angle_gamma", "angleGamma", 0]];
        let edited = before;
        for (const [name, member, sigma] of records) {
            const tag = "_edi_cell." + name + "_uncertainty";
            const line = new RegExp("^" + tag.replace(".", "\\.") + "[ \\t]+.*$", "mi");
            edited = line.test(edited) ? edited.replace(line, tag + " " + sigma) : edited + "\n" + tag + " " + sigma + "\n";
        }
        const file = currentText().file;
        const control = before.replace(/^_edi_cell\.[a-z_]+_uncertainty[ \t]+.*\n?/gmi, "");
        const refused = Session.project.applyText(file, control + "\n_unknown_category.value 17\n");
        verify(/unknown_category/.test(refused), "The unrelated undeclared item still receives its own Text refusal");
        compare(currentText().text, before, "Refused Text leaves the suspended structure unchanged");
        compare(Session.project.applyText(file, edited), "", "Production Text Apply admits all registered fixed cell companions");
        compare(selectedFamilies(), [], "Text edits the suspended structure without selecting a mode family");
        compare(modeRows().length, 0, "Analysis exposes no amplitudes while the Text-edited strain is suspended");

        const checkCell = () => {
            const cell = Session.project.currentStructure.cell;
            for (const [name, member, sigma] of records) {
                const parameter = cell[member];
                verify(parameter.hasUncertainty && !parameter.free, "The imported " + name + " retains a reported fixed uncertainty");
                compare(parameter.uncertainty, sigma, "The " + name + " companion retains its authored zero or positive value");
            }
        };
        checkCell();

        const lines = currentText().text.split("\n");
        const adp = lines.findIndex(line => line.trim() === "_atom_site.adp_iso");
        verify(adp >= 0, "The real Text view writes the unrelated displacement parameter");
        let start = adp;
        while (lines[start - 1].trim().startsWith("_"))
            --start;
        let row = adp + 1;
        while (lines[row].trim().startsWith("_"))
            ++row;
        const tokens = lines[row].trim().split(/\s+/);
        compare(tokens[0], "C1", "The independent parent fixture starts with the named carbon site");
        tokens[adp - start] = (Number(tokens[adp - start]) + .01).toString();
        lines[row] = tokens.join(" ");
        compare(Session.project.applyText(file, lines.join("\n")), "", "An unrelated displacement edit keeps the returned fixed cell companions");
        checkCell();

        setFamilyList(["strain"]);
        fuzzyCompare(coefficient().value, signed, 1e-10, "Reactivation keeps the signed strain in its held basis");
        verify(coefficient().hasUncertainty && coefficient().uncertainty > 0, "Reactivation projects the edited fixed cell uncertainty into the held strain");
    }

    function checkAuthoredCoSiOMoments() {
        const model = Session.project.currentStructure.atomSiteMoments;
        // These are the crystal-axis components in the original CoSiO structure fixture.
        for (const [label, expected] of [["Co1_1", [0.7, 2.6, 0.3]], ["Co2_1", [0, 2.97, 0]]]) {
            const index = Array.from({
                length: model.count
            }, (_, i) => model.text(i, "label")).indexOf(label);
            verify(index >= 0, "The authored CoSiO moment site survives the representation change: " + label);
            const values = model.components(index, "crystalaxis");
            verify(values.length >= 3, "The authored site still has three physical moment components");
            for (let axis = 0; axis < 3; ++axis)
                verify(Math.abs(values[axis] - expected[axis]) <= 1e-10, "The authored crystal-axis component is preserved: " + label + " axis " + axis);
        }
    }

    function checkSidebarHasNoModeTypes() {
        const page = Ui.page(app);
        for (const tier of ["basic", "extras", "info", "text", "tools", "settings"]) {
            const pane = Ui.selectSidebarTab(test, page, tier);
            verify(pane.item, "The current Structure " + tier + " sidebar loads its content");
            if (tier === "basic")
                verify(Ui.find(pane, "group.structures", true), "Main shows the actual Structures table");
            verify(!Render.descendants(pane).some(item => item.visible && (item.categoryId === "iso_mode_type" || /^Mode types(?: \(|$)/i.test(item.title || "") || /^(?:group\.iso_mode_type|modeTypes(?:\.|$))/.test(item.objectName))), "The Structure " + tier + " sidebar leaves family conversion to the Modes cell");
        }
        Ui.selectSidebarTab(test, page, "basic");
    }

    function toggleFamily(menu, token, enabled, keyboard = false) {
        const option = menuOption(menu, token);
        const expected = selectedFamilies().filter(family => family !== token);
        if (enabled)
            expected.push(token);
        expected.sort();
        compare(option.checked, !enabled, "The popup displays the current state of " + token + " before input");
        if (keyboard) {
            option.forceActiveFocus(Qt.TabFocusReason);
            verify(option.activeFocus, "The open Modes popup gives the requested family keyboard focus");
            keyClick(Qt.Key_Space);
        } else {
            press(option, false);
        }
        tryVerify(() => JSON.stringify(selectedFamilies()) === JSON.stringify(expected), 2000, "The Modes popup changes only the requested family state: " + token);
        tryCompare(option, "checked", enabled, 2000, "The open Modes popup follows the structure's family state");
        verify(menu.opened, "Changing a family keeps the Modes popup open for other selections");
    }

    function closeModesMenu(menu) {
        keyClick(Qt.Key_Escape);
        tryCompare(menu, "opened", false, 2000, "Escape closes the Modes popup");
    }

    function checkAtomBasedCoSiOModes() {
        openInput("atom-based-cosio");
        tryCompare(Session.project.currentStructure, "name", "cosio", 5000, "The authored CoSiO structure is selected");
        const cell = structureCell("modes");
        compare(Array.from(cell.checkedTokens), [], "The authored CoSiO row opens with its Modes selection empty");
        compare(selectedFamilies(), [], "The authored structure starts with no selected mode family");
        compare(modeRows().length, 0, "The atom-based structure starts with no analysis amplitudes");
        verify(!Ui.find(Ui.page(app), "group.iso_magneticmode", true), "The capture starts with the magnetic mode table hidden");
        verify(!Session.project.canUndo, "Opening the authored project adds no Undo entry");
        checkAuthoredCoSiOMoments();

        const menu = openCellMenu(cell);
        toggleFamily(menu, "mag", true, true);
        compare(selectedFamilies(), ["mag"], "Keyboard input selects just the magnetic family");
        compare(Array.from(cell.checkedTokens), ["mag"], "The rendered row reports the newly selected magnetic family");
        closeModesMenu(menu);
        verify(modeRows().some(row => row.category === "iso_magneticmode" && Math.abs(row.parameter.value) > 0), "The converted structure owns a nonzero magnetic amplitude");
        const table = findChild(structureModeGroup("iso_magneticmode"), "symmetryModes.list");
        verify(table && table.visible && table.count > 0, "Selecting Magnetic Mode-based makes the captured amplitude table visible");
        checkAuthoredCoSiOMoments();
        // The structure's file text is written off the GUI thread, so its derived atoms and bonds arrive a moment later.
        tryVerify(() => /_expanded_atom_site\.id/.test(Session.project.currentStructure.text.text), 5000, "The converted structure's text is complete");
        const mode = modeState();

        // Opening the mode group folded the Structures group, as the sidebar does unless a group is pinned.
        Ui.expandGroup(test, Probe, app, "group.structures");
        const inverseMenu = openCellMenu(structureCell("modes"));
        toggleFamily(inverseMenu, "mag", false, true);
        closeModesMenu(inverseMenu);
        compare(selectedFamilies(), [], "The inverse clears only the selected magnetic family");
        compare(modeRows().length, 0, "The atom-based inverse exposes no analysis amplitudes");
        checkAuthoredCoSiOMoments();

        press(Ui.control(Probe, app, "appBar.button.undo"), false);
        tryVerify(() => Array.from(structureCell("modes").checkedTokens).includes("mag"), 2000, "One rendered Undo restores the converted family in the Modes cell");
        tryVerify(() => Session.project.currentStructure.text.text === mode[2], 5000, "That Undo restores the structure's complete text");
        compare(modeState(), mode, "That Undo restores the signed amplitudes and complete magnetic basis");
        checkAuthoredCoSiOMoments();
    }
}
