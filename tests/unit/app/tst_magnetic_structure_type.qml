// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "NativeTurn.js" as Turn
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "MagneticStructureType"
    when: windowShown
    property var app
    property string selector: ""
    readonly property string mixedChild: "isodistort-output"
    readonly property var distortionFamilies: ["displacive", "occupancy", "strain"]
    readonly property var rotationValues: [-.014, .030, .040, -.014, .030, .040, -.014, .030, .040, -.014]
    SignalSpy {
        id: modeRefusal
        target: Session
        signalName: "refused"
    }
    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        RunLog.dismissCrash();
        AppState.reset();
        app = application.createObject(null, {
            width: 1400,
            height: 1000,
            visible: true
        });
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
    function openInput(name) {
        openProject(SettingsProof.copyProject(Probe.referenceUrl(name)));
    }
    function openProject(location) {
        verify(Session.openProject(location), "The application opens the captured or saved mode project");
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000, "The magnetic input's real workflow pages finish preparing");
        tryCompare(Session.project, "calculating", false, 15000, "The magnetic input calculation finishes before editing");
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
    }
    function groups(tier) {
        Ui.selectSidebarTab(test, Ui.page(app), tier);
        verify(waitForPolish(app.contentItem), "The selected sidebar completes its category layout");
        return Render.descendants(Ui.page(app)).filter(item =>
            item.categoryId !== undefined && item.objectName === "group." + item.categoryId &&
            item.shown && Ui.inPane(Ui.target(item)));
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
        verify(point && item.enabled, "A real visible enabled control receives the pointer");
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
    function typeChoice() {
        const table = findChild(Ui.page(app), "structures.list");
        verify(table && table.count > 0, "The Structures table has a real current row");
        table.positionViewAtIndex(Session.project.currentStructureIndex, ListView.Contain);
        table.forceLayout();
        const row = table.itemAtIndex(Session.project.currentStructureIndex);
        const choices = Render.descendants(row).filter(item => item.visible && typeof item.textAt === "function" && Array.from({
                length: item.count
            }, (_, i) => item.textAt(i)).includes("Crystal") && Array.from({
                length: item.count
            }, (_, i) => item.textAt(i)).includes("Magnetic"));
        compare(choices.length, 1, "An atom-based structure offers one Crystal or Magnetic choice");
        const oldType = Render.descendants(row).find(item => item.value === "Atom-based");
        verify(oldType, "The original atom-based Type column remains visible");
        verify(choices[0].mapToItem(row, 0, 0).x > oldType.mapToItem(row, 0, 0).x, "The Crystal or Magnetic column follows the original Type column");
        return choices[0];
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
        tryVerify(() => !popup || !popup.opened, 2000,
                  "The selector closes after pointer selection, including when its row is replaced");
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
        Ui.click(test, Probe, app, "structures.create");
        compare(typeChoice().currentText, "Crystal", "Create makes a Crystal structure");
        const ids = groups("basic").map(item => item.categoryId).concat(groups("extras").map(item => item.categoryId));
        verify(ids.includes("space_group"), "Crystal exposes its ordinary space group");
        verify(!ids.some(id => /magn|moment|parent_space_group|propagation/.test(id)), "Crystal exposes no magnetic groups, including moments");
    }
    function test_b_magnetic_cif_selects_magnetic() {
        openInput("magnetic");
        compare(typeChoice().currentText, "Magnetic", "A magnetic CIF opens as Magnetic even before a moment edit");
        const ids = groups("basic").map(item => item.categoryId);
        verify(ids.includes("space_group_magn") && !ids.includes("space_group"), "Magnetic space group replaces Space group on Main");
    }
    function test_c_switch_to_magnetic_opens_the_parent_popup() {
        openInput("crystal");
        const before = Session.project.currentStructure.text.text;
        choose(typeChoice(), "Magnetic");
        tryVerify(() => Probe.objectsWithProperty(app, "opened").some(item => item.opened && item.objectName === "structures.magneticPopup"), 1000, "Crystal to Magnetic opens the parent candidate popup");
        compare(Session.project.currentStructure.text.text, before, "Opening candidate selection preserves the parent structure");
    }
    function confirmation() {
        let dialog;
        tryVerify(() => {
            dialog = Probe.objectsWithProperty(app, "opened").find(item => item.opened && typeof item.standardButton === "function" && /moment|magnetic/i.test(item.title + " " + Ui.text(item.contentItem)));
            return !!dialog;
        }, 2000, "Dropping magnetic moments requires a visible confirmation");
        return dialog;
    }
    function test_d_return_to_crystal_requires_confirmation() {
        openInput("magnetic");
        const before = Session.project.currentStructure.text.text;
        choose(typeChoice(), "Crystal");
        let dialog = confirmation();
        press(dialog.standardButton(Dialog.Cancel) ?? dialog.standardButton(Dialog.No));
        compare(typeChoice().currentText, "Magnetic", "Cancelling keeps the magnetic structure type");
        compare(Session.project.currentStructure.text.text, before, "Cancelling retains the nonzero moments and every scientific declaration");
        choose(typeChoice(), "Crystal");
        dialog = confirmation();
        press(dialog.standardButton(Dialog.Ok) ?? dialog.standardButton(Dialog.Yes) ?? dialog.standardButton(Dialog.Discard));
        compare(typeChoice().currentText, "Crystal", "Confirming returns the structure to Crystal");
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
        verify(!extra.some(owner => owner.categoryId === "space_group_magn_symbols"),
               "The magnetic symbol readouts appear only on Info");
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
        const parent = group("parent_space_group", "extras");
        compare(value(field(parent, ".it_number", "IT number")), "62", "An absent parent defaults to the magnetic group's own space group even when both groups agree");
        verify(/P\s*n\s*m\s*a/.test(value(field(parent, ".name_h_m_alt", "Name H-M alt"))), "The always-present Extra parent heading shows Pnma");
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

    function structureType() {
        const table = findChild(Ui.page(app), "structures.list");
        const index = Session.project.currentStructureIndex;
        verify(table && index >= 0 && index < table.count, "The mode witness has a current structure row");
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        const type = findChild(table.itemAtIndex(index), "structures.type." + index);
        verify(type && type.visible, "The real Structures Type cell is visible");
        return type.value;
    }

    function checkModeBasedRotations() {
        const owner = group("iso_rotationalmode", "basic", false);
        const table = findChild(owner, "rotationalModes.list");
        const expected = rotationValues;
        verify(table && table.count >= expected.length, "The rotational group includes every external row");
        for (let i = 0; i < expected.length; ++i) {
            table.positionViewAtIndex(i, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(i);
            const value = findChild(row, "rotationalMode.value." + i);
            compare(Number(value.text), expected[i], "The visible signed rotational value matches ISODISTORT");
            verify(!value.activeFocusOnTab && !Render.descendants(row).some(item => item.checkable),
                   "Rotational values offer neither an editor nor a free checkbox");
        }
        compare([structureType(), table.count], ["Mode-based", expected.length],
                "The Structures Type and exact rotational row count reflect the remaining families");
    }

    function checkAtomBasedModeVisibility() {
        compare(structureType(), "Atom-based", "The Structures Type is Atom-based after conversion or a rotation-only import");
        const modeGroup = /^iso_(magnetic|displacive|occupancy|strain|rotational)mode$/;
        const visibleGroups = groups("extras").concat(groups("basic"));
        verify(!visibleGroups.some(item => modeGroup.test(item.categoryId)),
               "Atom-based structures show no magnetic, distortion or rotational mode group");
        verify(!Probe.rows(Session.project.parameters).some(row => modeGroup.test(row.category)),
               "Atom-based structures expose no mode amplitudes in Parameters");
    }

    function familyChoice(kind) {
        const option = findChild(Ui.page(app), "modeTypes." + kind + ".description");
        verify(option && option.visible, "The requested family has a visible conversion selector");
        return option;
    }

    function modeRows() {
        return Probe.rows(Session.project.parameters).filter(row =>
            /^iso_(magnetic|displacive|occupancy|strain)mode$/.test(row.category));
    }

    function structureModeGroup(category) {
        const owner = group(category, "basic", false);
        verify(!Render.descendants(owner).some(item => item.visible &&
                   (item.objectName.includes(".species.") || /\.free\.\d+$/.test(item.objectName) ||
                    item.text === "Free")), "Structure leaves the mode Free controls to Analysis");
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
        const siblings = () => modeRows().filter(other => other.path !== row.path)
            .map(other => [other.path, other.parameter.value, other.parameter.free]).sort();
        const unchanged = siblings();
        const before = item.value;

        press(analysisCell(table, row.path, "name"), false);
        tryCompare(parameters, "selected", item, 2000, "Pointer selection addresses the expected amplitude");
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
        tryVerify(() => Math.abs(item.value - before) > 1e-6, 2000,
                  "Dragging the actual Analysis slider changes the selected amplitude");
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

    function convertFamily(kind, description) {
        group("iso_mode_type", "basic", false);
        const option = familyChoice(kind);
        verify(option.currentText !== description, "The " + kind + " family starts in the opposite representation");
        const converted = () => {
            const updated = findChild(Ui.page(app), "modeTypes." + kind + ".description");
            return updated && updated.visible && updated.currentText === description;
        };
        modeRefusal.clear();
        choose(option, description);
        tryVerify(() => converted() || modeRefusal.count > 0, 2000,
                  "The real Mode types choice publishes a conversion or a refusal");
        const refusal = modeRefusal.count > 0 ? modeRefusal.signalArguments[0][0] : "";
        verify(converted(), "Mode types converts " + kind + " to " + description + ". " + refusal);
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
            compare(Number(row[row.length - 1]), rotationValues[i],
                    "The saved Atom-based file retains the held signed rotational value");
        }
        verify(!/^\s*\d+\s/.test(lines[header + rotationValues.length + 1]),
               "The saved rotational amplitude loop contains exactly the captured rows");
        return saved;
    }

    function test_k_rotational_import_uses_atom_type_and_read_only_rows() {
        openInput("rotational-only");
        checkAtomBasedModeVisibility();
    }

    function test_l_mixed_modes_use_per_family_controls() {
        openInput("mixed");
        selectStructure(mixedChild);
        compare(structureType(), "Mode-based", "Fittable mode families control the mixed structure Type");
        checkModeBasedRotations();
        verify(!Probe.rows(Session.project.parameters).some(row =>
                   row.category === "iso_rotationalmode" && row.parameter.fittable),
               "The visible signed rotations remain outside the fittable parameter rows");
        const saved = saveHeldRotations();
        Session.closeProject();
        openProject(saved);
        selectStructure(mixedChild);
        checkModeBasedRotations();
        // ISODISTORT's mixed CoSiO child supplies the signed amplitude, ID and family size.
        const witnesses = [["displacive", 3, -.014, 11], ["occupancy", 3, -.014, 6], ["strain", 1, .030, 3]];
        for (const witness of witnesses)
            structureModeGroup("iso_" + witness[0] + "mode");
        analysisAmplitudes(witnesses);
    }

    function test_m_magnetic_modes_use_analysis_and_conversion_controls() {
        openInput("magnetic-only");
        compare(structureType(), "Mode-based", "The magnetic family controls the Structures Type");
        structureModeGroup("iso_magneticmode");
        // The algebraic CoSiO reference has four signed magnetic amplitude columns.
        analysisAmplitudes([["magnetic", 2, 1.5, 4]]);
        Ui.click(test, Probe, app, "appBar.tab.structure", true);
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        convertFamily("magnetic", "Atom-based");
        checkAtomBasedModeVisibility();
        convertFamily("magnetic", "Mode-based");
        compare(structureType(), "Mode-based", "Restoring the magnetic family restores the Structures Type");
        structureModeGroup("iso_magneticmode");
    }

    function selectStructure(name) {
        const project = Session.project;
        const index = project.structureIndex(name);
        verify(index >= 0, "The project contains the independently named structure " + name);
        project.currentStructureIndex = index;
        tryCompare(project.currentStructure, "name", name, 2000, "Structure selects the requested child or parent");
    }

    function parentChoice(kind) {
        const choice = findChild(Ui.page(app), "modeTypes." + kind + ".parent");
        verify(choice && choice.visible, "Mode types exposes the distortion Parent selector");
        return choice;
    }

    function chooseParent(kind, name) {
        group("iso_mode_type", "basic", false);
        const selector = parentChoice(kind);
        if (selector.currentText !== name)
            choose(selector, name);
        tryVerify(() => parentChoice(kind).currentText === name, 2000,
                  "The real Parent selector names the selected reference");
    }

    function checkInverse(kind, parent, atomFile = "") {
        const oracle = JSON.parse(Probe.readReferenceFile("mode-inverse.json"))[parent][kind];
        const rows = modeRows().filter(row => row.category === "iso_" + kind + "mode");
        compare(rows.length, oracle.length, "The signed inverse has every independently mapped amplitude");
        for (let i = 0; i < oracle.length; ++i) {
            const row = rows.find(candidate => candidate.path.endsWith("[" + (i + 1) + "].value"));
            verify(row, "The inverse amplitude has its numbered Analysis identity");
            let tolerance = oracle[i][1];
            if (kind === "strain") {
                const tag = "_cell.length_" + "abc"[i];
                const line = atomFile.split(/\r?\n/).find(record => record.trim().startsWith(tag + " "));
                verify(line, "The Atom-based file gives the printed cell length for strain");
                const printed = line.trim().split(/\s+/)[1].split("(")[0];
                const decimals = (printed.split(".")[1] || "").length;
                // The native CIF import can round the cell before the inverse. Propagate
                // the half-last-digit interval of the Atom-based file through L / L_parent - 1.
                tolerance += 0.5 * Math.pow(10, -decimals) / oracle[i][2];
            }
            fuzzyCompare(row.parameter.value, oracle[i][0], tolerance,
                         "The inverse amplitude has the independently mapped value and sign");
        }
    }

    function clearMixedFamilies() {
        for (const kind of distortionFamilies) {
            convertFamily(kind, "Atom-based");
            verify(!modeRows().some(row => row.category === "iso_" + kind + "mode"),
                   "Converting one family removes its Analysis amplitudes");
        }
    }

    function test_n_mixed_modes_reopen_held_rotations() {
        openInput("mixed");
        selectStructure(mixedChild);
        clearMixedFamilies();
        checkAtomBasedModeVisibility();
        const saved = saveHeldRotations();
        Session.closeProject();
        openProject(saved);
        selectStructure(mixedChild);
        checkAtomBasedModeVisibility();
        const atomFile = SettingsProof.text(saved, "structures/" + mixedChild + ".edi");
        for (const kind of distortionFamilies) {
            chooseParent(kind, "reference-parent");
            compare(familyChoice(kind).currentText, "Atom-based", "Choosing an explicit parent keeps the pending family Atom-based");
            convertFamily(kind, "Mode-based");
            checkInverse(kind, "reference-parent", atomFile);
        }
        checkModeBasedRotations();
    }

    function test_o_parent_record_converts_all_families() {
        openInput("parent-record");
        compare(structureType(), "Atom-based", "The parent-record control starts with coordinates alone");
        const sizes = [6, 2, 6];
        for (let i = 0; i < distortionFamilies.length; ++i) {
            const kind = distortionFamilies[i];
            group("iso_mode_type", "basic", false);
            const selector = parentChoice(kind);
            verify(/parent record$/i.test(selector.currentText), "The analytic control uses the declared parent record");
            convertFamily(kind, "Mode-based");
            compare(modeRows().filter(row => row.category === "iso_" + kind + "mode").length,
                    sizes[i], "The cubic parent control supplies every independent amplitude");
        }
    }

    function test_p_pending_parent_rename_and_name_reuse() {
        openInput("mixed");
        selectStructure(mixedChild);
        clearMixedFamilies();
        for (const kind of distortionFamilies)
            chooseParent(kind, "reference-parent");

        const project = Session.project;
        const selected = project.structureAt(project.structureIndex("reference-parent"));
        const replacement = project.structureAt(project.structureIndex("alternate-parent"));
        selected.name = "renamed-parent";
        compare(selected.name, "renamed-parent", "The original reference structure is renamed in place");
        group("iso_mode_type", "basic", false);
        const renamed = distortionFamilies.map(kind => parentChoice(kind).currentText);
        replacement.name = "reference-parent";
        compare(replacement.name, "reference-parent", "The distinct compatible structure takes the old name");
        const reused = distortionFamilies.map(kind => parentChoice(kind).currentText);
        const expected = distortionFamilies.map(() => "renamed-parent");
        compare([renamed, reused], [expected, expected], "Pending choices follow the renamed structure through reuse of its old name");
        project.undo();
        project.undo();
        compare(distortionFamilies.map(kind => parentChoice(kind).currentText),
                distortionFamilies.map(() => "reference-parent"), "Undo restores each pending selection to the restored name");
        project.structureAt(project.structureIndex("reference-parent")).name = "renamed-parent";
        project.structureAt(project.structureIndex("alternate-parent")).name = "reference-parent";
        const atomFile = project.currentStructure.text.text;
        for (const kind of distortionFamilies) {
            convertFamily(kind, "Mode-based");
            checkInverse(kind, "reference-parent", atomFile);
        }
    }

    function closeModeRefusal() {
        let dialog;
        tryVerify(() => {
            dialog = Probe.objectsWithProperty(app, "opened").find(item =>
                item.opened && item.objectName === "change.error" && typeof item.close === "function");
            return dialog !== undefined;
        }, 2000, "The application presents the parent refusal to the user");
        dialog.close();
        tryCompare(dialog, "visible", false, 2000, "The refusal finishes closing before the next Parent selection");
    }

    function test_q_active_parent_removal_and_name_reuse() {
        openInput("mixed");
        selectStructure(mixedChild);
        const project = Session.project;
        for (const kind of distortionFamilies)
            chooseParent(kind, "reference-parent");
        const basis = project.currentStructure.text.text;
        project.removeStructure(project.structureIndex("reference-parent"));
        compare(project.structureIndex("reference-parent"), -1, "The chosen parent is removed from the project");
        selectStructure(mixedChild);
        compare(project.currentStructure.text.text, basis, "Removing a parent retains the active child basis and amplitudes");

        project.undo();
        selectStructure(mixedChild);
        group("iso_mode_type", "basic", false);
        compare(distortionFamilies.map(kind => parentChoice(kind).currentText),
                distortionFamilies.map(() => "reference-parent"), "One Undo restores the original active parent selections");
        project.removeStructure(project.structureIndex("reference-parent"));
        verify(project.loadStructure(Probe.referenceUrl("reused-parent.edi")),
               "The project adds a different compatible structure under the removed name");
        verify(project.structureIndex("reference-parent") >= 0,
               "The replacement structure has the original parent spelling");
        selectStructure(mixedChild);
        group("iso_mode_type", "basic", false);
        compare(project.currentStructure.text.text, basis, "Name reuse preserves the old numerical basis");
        verify(distortionFamilies.every(kind => parentChoice(kind).currentIndex < 0),
               "Reusing a removed name leaves every family waiting for an explicit parent");
        const kind = "displacive";
        convertFamily(kind, "Atom-based");
        modeRefusal.clear();
        choose(familyChoice(kind), "Mode-based");
        tryCompare(modeRefusal, "count", 1, 2000, "A removed choice cannot be used to recreate the family");
        verify(/choose.*parent/i.test(modeRefusal.signalArguments[0][0]),
               "The refused conversion requires a new parent selection");
        closeModeRefusal();
        chooseParent(kind, "reference-parent");
        convertFamily(kind, "Mode-based");
        checkInverse(kind, "alternate-parent");
    }

    function test_r_active_parent_replacement_is_atomic() {
        openInput("replacement");
        selectStructure(mixedChild);
        const kind = "occupancy";
        chooseParent(kind, "reference-parent");
        checkInverse(kind, "reference-parent");
        const occupancy = modeRows().find(row => row.path.endsWith("iso_occupancymode[4].value"));
        verify(occupancy && occupancy.parameter.fittable, "The selected O1 amplitude is independently fittable");
        occupancy.parameter.free = true;
        const state = () => [
            modeRows().map(row => [row.path, row.parameter.value, row.parameter.free,
                                  String(row.parameter.uncertainty)]),
            parentChoice(kind).currentText
        ];
        tryVerify(() => occupancy.parameter.free, 2000, "The replacement witness holds a nondefault Free flag");
        const before = state();
        for (const [invalid, reason] of [["wrong-group", /space group/i], ["wrong-sites", /atom of its species/i]]) {
            modeRefusal.clear();
            choose(parentChoice(kind), invalid);
            tryCompare(modeRefusal, "count", 1, 2000, "The normal Parent control reports one incompatible replacement");
            verify(reason.test(modeRefusal.signalArguments[0][0]), "The refusal identifies the independently changed parent property");
            compare(state(), before, "A refused Parent choice preserves the visible parameters and selected reference");
            closeModeRefusal();
        }
        chooseParent(kind, "alternate-parent");
        checkInverse(kind, "alternate-parent");
        Ui.click(test, Probe, app, "appBar.button.undo", true);
        tryVerify(() => parentChoice(kind).currentText === "reference-parent", 2000,
                  "One ordinary edit Undo restores the original Parent selection");
        compare(state(), before, "One edit Undo restores the signed values, Free flags and s.u.");
    }

}
