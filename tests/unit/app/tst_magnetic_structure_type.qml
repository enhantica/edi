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
        verify(Session.openProject(SettingsProof.copyProject(Probe.referenceUrl(name))), "The app opens the independently authored " + name + " input: " + Session.lastError);
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000, "The magnetic input's real workflow pages finish preparing");
        tryCompare(Session.project, "calculating", false, 15000, "The magnetic input calculation finishes before editing");
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
    }
    function visibleGroups() {
        return Render.descendants(Ui.page(app)).filter(item => item.categoryId !== undefined && item.shown && Ui.inPane(Ui.target(item)));
    }
    function groups(tier) {
        Ui.click(test, Probe, app, "sideBar.tab." + tier);
        verify(waitForPolish(app.contentItem), "The selected sidebar completes its category layout");
        return visibleGroups();
    }
    function group(id, tier = "basic") {
        const found = groups(tier).filter(item => item.categoryId === id);
        compare(found.length, 1, "The selected sidebar contains exactly one " + id + " group");
        Ui.expandGroup(test, Probe, app, "group." + id);
        return found[0];
    }
    function press(item) {
        Ui.scrollIntoView(item);
        app.update();
        verify(waitForRendering(app.contentItem), "The pointer target finishes its rendered layout");
        const point = Ui.clickPoint(item);
        verify(point && item.enabled, "A real visible enabled control receives the pointer");
        let inputDelay = 0;
        for (let parent = item.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                inputDelay = Math.max(inputDelay, parent.pressDelay + 1);
        mouseClick(item, point.x, point.y, undefined, undefined, inputDelay);
        app.update();
        verify(waitForRendering(app.contentItem), "The real pointer action produces its rendered result");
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
        verify(table && table.count === 1, "The mode witness has one visible structure row");
        table.forceLayout();
        const type = findChild(table.itemAtIndex(0), "structures.type.0");
        verify(type && type.visible, "The real Structures Type cell is visible");
        return type.value;
    }

    function checkRotations(expectedType) {
        const owner = group("iso_rotationalmode");
        const table = findChild(owner, "rotationalModes.list");
        const expected = [-.014, .030, .040, -.014, .030, .040, -.014, .030, .040, -.014];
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
        compare([structureType(), table.count], [expectedType, expected.length],
                "The Structures Type and exact rotational row count reflect the remaining families");
    }

    function familyChoice(kind) {
        const option = findChild(Ui.page(app), "modeTypes." + kind + ".description");
        verify(option && option.visible, "The requested family has a visible conversion selector");
        return option;
    }

    function freeModeRows() {
        return Probe.rows(Session.project.parameters).filter(row =>
            row.category.startsWith("iso_") && row.parameter.free).map(row => row.path).sort();
    }

    function speciesControls(owner, prefix, species, expectedCount) {
        const box = Render.descendants(owner).find(item =>
            item.objectName.startsWith(prefix + ".species.") && item.text === species);
        verify(box && box.visible, "The independently named species has a visible free and fix control");
        compare(box.checkState, Qt.Unchecked, "The imported species starts fixed");
        const before = freeModeRows();
        press(box);
        tryCompare(box, "checkState", Qt.Checked, 1000, "A pointer action frees the selected species");
        const freed = freeModeRows().filter(path => !before.includes(path));
        compare(freed.length, expectedCount, "The parameter table gains exactly the external species columns");
        press(box);
        tryCompare(box, "checkState", Qt.Unchecked, 1000, "A second pointer action fixes the same species");
        compare(freeModeRows(), before, "Fixing that species restores the original parameter set");
    }

    function test_k_rotational_import_uses_atom_type_and_read_only_rows() {
        openInput("rotational-only");
        checkRotations("Atom-based");
    }

    function test_l_mixed_modes_use_per_family_controls() {
        openInput("mixed");
        compare(structureType(), "Mode-based", "Fittable mode families control the mixed structure Type");
        speciesControls(group("iso_displacivemode"), "distortionModes.displacive", "Si", 2);
        speciesControls(group("iso_occupancymode"), "distortionModes.occupancy", "Si", 1);
        group("iso_mode_type");
        for (const kind of ["displacive", "occupancy", "strain"]) {
            const option = familyChoice(kind);
            compare(option.currentText, "Mode-based", "The captured " + kind + " family starts mode-based");
            choose(option, "Atom-based");
            if (kind !== "strain") {
                tryCompare(familyChoice(kind), "currentText", "Atom-based", 2000,
                           "Choosing Atom-based converts the selected " + kind + " family");
            }
        }
        checkRotations("Atom-based");
    }

    function test_m_magnetic_modes_use_species_and_conversion_controls() {
        openInput("magnetic-only");
        compare(structureType(), "Mode-based", "The magnetic family controls the Structures Type");
        const pane = Ui.selectSidebarTab(test, Ui.page(app), "basic");
        Ui.expandGroup(test, Probe, app, "group.iso_magneticmode");
        const magneticGroup = Ui.find(pane, "group.iso_magneticmode", true);
        verify(magneticGroup, "Before conversion, the Main pane shows the magnetic mode group");
        const amplitudeTable = findChild(magneticGroup, "symmetryModes.list");
        verify(amplitudeTable && amplitudeTable.visible, "Mode-based structures show the magnetic amplitude table");
        tryVerify(() => Render.descendants(amplitudeTable).some(item =>
            item.objectName.startsWith("symmetryMode.amplitude.") && item.visible && item.editable),
            2000, "Mode-based structures show editable magnetic amplitude rows");
        const magneticRows = Probe.rows(Session.project.parameters).filter(row => row.category === "iso_magneticmode");
        compare(magneticRows.length, 4, "The imported cobalt family retains all four mode parameters");
        verify(magneticRows.every(row => !row.parameter.free), "The imported cobalt modes start fixed");
        speciesControls(magneticGroup, "symmetryModes", "Co", 4);
        compare(Render.descendants(pane).filter(item =>
            item.categoryId === "iso_mode_type" && item.shown && Ui.inPane(Ui.target(item))).length, 1,
                "The selected sidebar contains exactly one mode conversion group");
        Ui.expandGroup(test, Probe, app, "group.iso_mode_type");
        choose(familyChoice("magnetic"), "Atom-based");
        tryCompare(familyChoice("magnetic"), "currentText", "Atom-based", 2000,
                   "The magnetic family converts through its own control");
        compare(structureType(), "Atom-based", "Dropping the magnetic family updates the Structures Type");
        verify(waitForPolish(app.contentItem), "The converted structure completes the sidebar layout");
        verify(!Render.descendants(pane).some(item => item.categoryId === "iso_magneticmode" && item.shown),
                "After conversion to Atom-based, the magnetic amplitude and species controls are hidden");
        verify(!Ui.find(Ui.page(app), "group.iso_magneticmode", true),
               "The converted structure has no visible magnetic mode group");
        choose(familyChoice("magnetic"), "Mode-based");
        tryCompare(familyChoice("magnetic"), "currentText", "Mode-based", 2000,
                   "The magnetic family can be restored through the same actual control");
        verify(waitForPolish(app.contentItem), "The restored family completes the sidebar layout");
        verify(Ui.find(pane, "group.iso_magneticmode", true),
                "Converting back to Mode-based restores the magnetic amplitude and species controls");
    }

    function openMainGroup(pane, groupId) {
        const owner = Ui.find(pane, "group." + groupId, true);
        verify(owner, "The active Main pane exposes " + groupId);
        if (owner.collapsed)
            press(Ui.target(owner));
        tryVerify(() => !owner.collapsed && Math.abs(owner.height -
            (owner.titleArea.height + owner.spacing + owner.contentHeight + owner.bottomPadding)) < 0.01,
            2000, "The Main group opens and completes its layout: " + groupId);
        return owner;
    }

    function mainFamilyChoice(pane, kind) {
        const owner = Ui.find(pane, "group.iso_mode_type", true);
        const option = Ui.find(owner, "modeTypes." + kind + ".description", true);
        verify(option, "The active Main pane exposes the " + kind + " family selector");
        return option;
    }

    function checkAmplitudeControl(pane, groupId, prefix, requirement) {
        const owner = openMainGroup(pane, groupId);
        let control;
        tryVerify(() => {
            control = Render.descendants(owner).find(item =>
                item.objectName.startsWith(prefix) && item.enabled && item.editable && Ui.inPane(item));
            return !!control;
        }, 2000, requirement);
        Ui.scrollIntoView(control);
        tryVerify(() => Ui.exposed(control), 2000, requirement);
    }

    function test_n_magnetic_conversion_preserves_displacive_modes() {
        openInput("wish");
        const project = Session.project;
        const ho = project.structureIndex("Ho2BaCuO5");
        verify(ho >= 0, "The WISH project contains the published Ho2BaCuO5 phase");
        project.currentStructureIndex = ho;
        verify(waitForPolish(app.contentItem), "The selected WISH phase completes its sidebar layout");

        const pane = Ui.selectSidebarTab(test, Ui.page(app), "basic");
        openMainGroup(pane, "iso_mode_type");
        compare(mainFamilyChoice(pane, "magnetic").currentText, "Mode-based", "The published WISH magnetic family starts Mode-based");
        compare(mainFamilyChoice(pane, "displacive").currentText, "Mode-based", "The published WISH displacive family starts Mode-based");
        checkAmplitudeControl(pane, "iso_magneticmode", "symmetryMode.amplitude.",
                              "Before conversion, the magnetic amplitude editor is visible and reachable");
        checkAmplitudeControl(pane, "iso_displacivemode", "distortionMode.displacive.amplitude.",
                              "Before conversion, the displacive amplitude editor is visible and reachable");

        openMainGroup(pane, "iso_mode_type");
        choose(mainFamilyChoice(pane, "magnetic"), "Atom-based");
        tryCompare(mainFamilyChoice(pane, "magnetic"), "currentText", "Atom-based", 2000,
                   "The magnetic family converts through its own selector");
        compare(mainFamilyChoice(pane, "displacive").currentText, "Mode-based",
                "Converting Magnetic preserves the displacive family's Mode-based selector");
        verify(waitForPolish(app.contentItem), "The converted WISH phase completes its sidebar layout");
        verify(!Ui.find(pane, "group.iso_magneticmode", true),
               "With Displacive still Mode-based, the Atom-based magnetic family has no visible amplitude group");
        verify(!Render.descendants(pane).some(item => Ui.inPane(item) &&
            (item.objectName.startsWith("symmetryMode.amplitude.") ||
             item.objectName.startsWith("symmetryModes.species."))),
               "The Structure sidebar has no reachable magnetic amplitude editor or species control");
        checkAmplitudeControl(pane, "iso_displacivemode", "distortionMode.displacive.amplitude.",
                              "After magnetic conversion, the displacive amplitude editor stays visible and reachable");
    }
}
