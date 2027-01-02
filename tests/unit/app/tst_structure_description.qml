import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "ExperimentText.js" as ExperimentText

Item {
    id: surface
    width: 1200
    height: 900
    readonly property url fullReference: Qt.resolvedUrl("../../fixtures/legacy_structure_project/project")
    readonly property url uiReference: Qt.resolvedUrl("../../fixtures/legacy_structure_project/compact-project")
    readonly property url uiSaved: Qt.resolvedUrl("../../fixtures/legacy_structure_project/compact-saved")
    readonly property url magneticReference: Qt.resolvedUrl("../../fixtures/magnetic_pnma/app-project")
    TestCase {
        id: test
        name: "StructureDescription"
        when: windowShown
        visible: true
        width: 1200
        height: 900
        property var page
        property url scratch
        Component {
            id: pageFactory
            StructurePage {
                current: true
                visible: true
            }
        }
        function init() {
            openFixture(surface.uiReference);
        }
        function openFixture(reference) {
            if (page) {
                page.destroy();
                Session.closeProject();
            }
            scratch = SettingsProof.copyProject(reference);
            verify(Session.openProject(scratch), "The Structure test opens its independently saved project");
            tryCompare(Session.project, "calculating", false, 15000, "The input finishes calculating before UI input");
            page = pageFactory.createObject(test, {
                width: test.width,
                height: test.height
            });
            verify(page !== null, "Structure description uses the production Structure page");
            tryVerify(() => page.structure !== null && findChild(page, "structures.list") !== null, 1000, "The production Structure page binds the actual saved project");
            click("sideBar.tab.basic");
        }
        function cleanup() {
            Session.closeProject();
            if (page)
                page.destroy();
            page = null;
        }
        function click(name) {
            const item = typeof name === "string" ? findChild(page, name) : name;
            verify(item !== null, "The production Structure page exposes the requested real control");
            const target = Ui.target(item);
            Ui.scrollIntoView(target);
            tryVerify(() => item.enabled && Ui.clickPoint(target) !== null, 1000, "The production Structure control is enabled and exposed before real input");
            verify(waitForPolish(page), "The actual Structure page finishes layout before input");
            const point = Ui.clickPoint(target);
            mouseClick(target, point.x, point.y);
            verify(waitForRendering(page), "The production Structure page renders the real input");
        }
        function expand(name) {
            const group = findChild(page, name);
            verify(group !== null, "The production Structure page exposes the requested group");
            if (group.collapsed)
                click(group);
            else
                Ui.scrollIntoView(Ui.target(group));
            tryCompare(group, "collapsed", false, 1000, "The actual Structure group opens through its real header");
            tryVerify(() => Math.abs(group.height - group.implicitHeight) < 1, 2000, "The real Structure group reaches its expanded geometry before input");
            verify(waitForPolish(group), "The actual Structure group's layout finishes before observation");
            return group;
        }
        function groups() {
            return Render.descendants(page).filter(item => item.visible && typeof item.categoryId === "string" && typeof item.collapsed === "boolean");
        }
        function moments() {
            const found = groups().filter(item => item.categoryId === "atom_site_moment");
            compare(found.length, 1, "Moments remains present for a structure without magnetic sites");
            expand("group.atom_site_moment");
            Ui.scrollIntoView(found[0]);
            verify(waitForPolish(found[0]), "The real moments group completes layout");
            return found[0];
        }
        function magneticGroups() {
            return groups().filter(item => ["space_group_magn", "parent_propagation_vector", "magnetic_form_factor"].includes(item.categoryId));
        }
        function choose(combo, label) {
            verify(combo !== null && combo.enabled, "The magnetic choice is reachable through its real control");
            const index = Array.from({
                length: combo.count
            }, (_, i) => combo.textAt(i)).indexOf(label);
            verify(index >= 0, "The magnetic control offers the independently specified ion or none");
            Ui.scrollIntoView(combo);
            tryVerify(() => combo.enabled && Ui.clickPoint(combo) !== null, 1000, "The magnetic control has an exposed pointer target after its group opens");
            const point = Ui.clickPoint(combo);
            mouseClick(combo, point.x, point.y);
            tryCompare(combo.popup, "opened", true, 1000, "Pointer input opens the actual magnetic selector");
            const list = combo.popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 1000, "The requested magnetic choice is visible in the real popup");
            const entry = list.itemAtIndex(index);
            mouseClick(entry, entry.width / 2, entry.height / 2);
            tryCompare(combo.popup, "visible", false, 1000, "Selecting an ion dismisses the real popup");
        }
        function structureCells(index, token) {
            const table = findChild(expand("group.structures"), "structures.list");
            verify(table && table.count > index, "The Structures table has the requested actual row");
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            tryVerify(() => table.itemAtIndex(index)?.styledCells, 2000, "The requested Structures row finishes column layout");
            const headers = Render.cells(table.headerItem);
            const row = table.itemAtIndex(index);
            const cells = row.styledCells.children.filter(item => item.visible && item.width > 0);
            const columns = ["Name", "Structure", "Calculation", "Modes"];
            compare(headers.length, 7, "The table has exactly two leading, four named and one trailing column");
            compare(cells.length, headers.length, "Every heading has exactly one visible cell below it");
            compare(headers.slice(2, 6).map(item => item.text), columns,
                "The four named headings follow the two leading columns in order");
            compare(cells.slice(2, 6).map(item => item.objectName),
                ["name", "structure", "calculation", "modes"].map(column => "structures." + column + "." + index),
                "Each real description control is under its own named heading");
            for (let column = 2; column < 6; ++column)
                verify(Math.abs(cells[column].mapToItem(table, 0, 0).x - headers[column].mapToItem(table, 0, 0).x) < 1,
                    "The heading and its cell share the same column origin: " + columns[column - 2]);
            compare(cells[3].token, token, "The row names the expected crystallographic structure kind");
            compare(cells[4].token, "rietveld", "The atom-based example uses Rietveld calculation");
            compare(cells[5].checkedTokens, [], "The atom-based row has no symmetry-mode family enabled");
            return cells.slice(2, 6);
        }
        function openMenu(cell) {
            click(cell);
            const menu = findChild(cell, cell.objectName + ".menu");
            verify(menu, "The labeled cell owns the requested menu");
            tryCompare(menu, "opened", true, 2000, "A real press opens the cell's own menu");
            return menu;
        }
        // Keep the banked selector while checking the current Structure columns.
        function test_type_column_is_disabled_after_name() {
            const before = SettingsProof.projectBytes(scratch);
            const current = Session.project.currentStructure;
            const cells = structureCells(0, "crystal");
            const prior = cells.map(cell => [cell.value ?? null, cell.token ?? null, cell.checkedTokens ?? null]);
            for (const cell of cells.slice(1)) {
                const menu = openMenu(cell);
                verify(SettingsProof.key(cell, Qt.Key_Escape), "A physical Escape reaches the opened menu");
                tryCompare(menu, "visible", false, 2000, "Escape closes the opened menu without making a choice");
            }
            compare(structureCells(0, "crystal").map(cell => [cell.value ?? null, cell.token ?? null, cell.checkedTokens ?? null]),
                prior, "Inspecting the available choices preserves the name and all description values");
            compare(Session.project.currentStructure, current, "Inspecting a row does not replace its structure");
            compare(Session.project.modified, false, "Opening and dismissing menus makes no project edit");
            compare(SettingsProof.projectBytes(scratch), before, "Inspecting menus changes no on-disk project member");
            verify(Session.save(), "The compact project saves through the ordinary Save operation after inspecting the menus");
            tryCompare(Session.project, "saving", false, 10000, "The compact project finishes saving before checking its bytes");
            const reference = SettingsProof.projectBytes(surface.uiReference);
            const saved = SettingsProof.projectBytes(scratch);
            verify(!reference.error && !saved.error && Object.keys(reference).length > 0,
                "The compact project witness reads every reference and saved member");
            const referenceNames = Object.keys(reference).sort();
            compare(Object.keys(saved).sort(), referenceNames, "Ordinary Save preserves the compact project's member list");
            // The project is of an older format, so its experiment is written in today's (edi ADR-0129). The whole text is
            // in compact-saved: the reference's values and rows under today's names, in today's order of categories.
            const experiment = "experiments/d20.edi";
            const expected = SettingsProof.text(surface.uiSaved, "d20.edi");
            verify(expected.length > 0, "The expected text of the saved experiment is read");
            compare(SettingsProof.text(scratch, experiment), expected, "Save writes the older experiment in today's names and order, with every value and row kept in place");
            // The structure's calculated Cartesian zeros are written as 0 today, and every other byte stays.
            const structure = "structures/cosio.edi";
            const original = SettingsProof.fileObservation(surface.uiReference, structure);
            verify(original.exists && !original.error, "The stored structure is read");
            compare(SettingsProof.fileObservation(scratch, structure).base64, Qt.btoa(ExperimentText.exactZeros(original.text)), "Save preserves every byte of the structure outside its calculated Cartesian zeros");
            const changed = referenceNames.filter(name => name !== experiment && name !== structure && saved[name] !== reference[name]);
            compare(changed, [], "Ordinary Save preserves every compact project member outside the two clock fields: " +
                                 changed.join(", "));
        }
        function test_create_structure_is_atom_based() {
            expand("group.structures");
            const table = findChild(page, "structures.list"), count = table.count;
            verify(count > 0, "The real Create action starts from the existing saved structure");
            click("structures.create");
            const dialog = findChild(page, "structures.createDialog");
            verify(dialog, "The real Create action exposes its named dialog");
            tryCompare(dialog, "opened", true, 2000, "The Create dialog opens through the button");
            compare(table.count, count, "Opening the Create dialog makes no structure yet");
            click(findChild(dialog, "structures.createDialog.create"));
            tryCompare(table, "count", count + 1, 3000, "Confirming the dialog adds exactly one structure");
            tryCompare(dialog, "visible", false, 2000, "The accepted dialog closes fully");
            const index = Session.project.currentStructureIndex;
            compare(index, count, "The newly created structure is the current last row");
            structureCells(index, "crystal");
            verify(Session.project.currentStructure.atomSites.count > 0, "The new Crystal has real atom sites");
            compare(magneticGroups().length, 0, "A fresh Crystal shows no magnetic groups");
            compare(groups().filter(item => item.categoryId === "atom_site_moment").length, 0,
                "A fresh Crystal shows no Moments group");
        }
        function ion(row) {
            const table = findChild(moments(), "atomSiteMoments.list");
            verify(table && row < table.count, "The real Moments table has the requested atom-site row");
            return findChild(table.itemAtIndex(row), "atomSiteMoment.ion." + row);
        }
        function setIon(row, value) {
            choose(ion(row), value);
            tryVerify(() => ion(row)?.currentText === value, 3000, "The actual moment selector publishes the new ion");
        }
        // The banked moments case now uses the magnetic-type chooser.
        function test_moments_appear_and_disappear_via_atom_site_input() {
            compare(magneticGroups().length, 0, "A Crystal hides the magnetic groups");
            compare(groups().filter(item => item.categoryId === "atom_site_moment").length, 0,
                "A Crystal hides the Moments group");
            openFixture(surface.magneticReference);
            verify(magneticGroups().some(item => item.categoryId === "space_group_magn"),
                "A Magnetic structure shows its magnetic space group");
            const table = findChild(moments(), "atomSiteMoments.list");
            verify(table && table.count === 6, "The saved magnetic fixture contains its six independently authored sites");
            for (const [index, label] of ["Co1_1", "Co2_1"].entries()) {
                const cell = findChild(table.itemAtIndex(index), "atomSiteMoment.label." + index);
                verify(cell && cell.value === label, "The magnetic control acts on the authored cobalt site " + label);
            }
            setIon(0, "none");
            tryVerify(() => {
                const first = findChild(table.itemAtIndex(0), "atomSiteMoment.mx.0");
                return first && first.active === false && first.item === null;
            }, 2000, "A site without a moment exposes no editable x component");
            setIon(0, "Co2+");
            tryVerify(() => {
                const restored = findChild(table.itemAtIndex(0), "atomSiteMoment.mx.0");
                return restored && restored.active === true && restored.item !== null;
            }, 2000, "Restoring the ion enables that site's real moment component");
            for (let row = 0; row < table.count; ++row) {
                const selector = ion(row);
                verify(selector, "Every site retains its real moment selector");
                if (selector.currentText !== "none")
                    setIon(row, "none");
            }
            tryCompare(Session.project, "calculating", false, 15000, "Removing the last moment finishes its calculation");
            verify(magneticGroups().some(item => item.categoryId === "space_group_magn"),
                "Removing moments does not change the structure's declared Magnetic kind");
            const menu = openMenu(structureCells(0, "magnetic")[1]);
            const crystal = Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
                .find(item => item.objectName === "structures.structure.0.option.crystal");
            verify(crystal, "The Magnetic row offers the Crystal choice");
            click(crystal);
            const confirm = findChild(page, "structures.typeDialog.confirm");
            verify(confirm, "Changing structure kind requires its real confirmation");
            tryCompare(confirm, "opened", true, 2000);
            click(confirm.standardButton(Dialog.Ok) ?? confirm.standardButton(Dialog.Yes));
            tryCompare(Session.project.currentStructure, "magnetic", false, 3000);
            tryVerify(() => magneticGroups().length === 0 &&
                !groups().some(item => item.categoryId === "atom_site_moment"), 3000,
                "Choosing Crystal hides the magnetic groups and Moments");
        }
        function test_magnetic_structure_bytes_survive_save_and_reload() {
            openFixture(surface.magneticReference);
            setIon(0, "none");
            setIon(0, "Co2+");
            verify(magneticGroups().some(item => item.categoryId === "space_group_magn"),
                "The real edit is on a structure with a visible magnetic space group");
            tryCompare(Session.project, "calculating", false, 15000, "The new moment finishes calculating before saving");
            verify(Session.save(), "The public Save operation writes the magnetic structure created by real input");
            tryCompare(Session.project, "modified", false, 10000, "The magnetic save finishes before observing the saved bytes");
            const before = SettingsProof.fileObservation(scratch, "structures/cosio.edi");
            verify(before.exists && !before.error && /_atom_site_moment\./.test(before.text), "The saved structure actually contains its atom-site moment records");
            page.destroy();
            page = null;
            verify(waitForRendering(test), "The Structure page finishes teardown before the persistence round trip");
            Session.closeProject();
            verify(Session.openProject(scratch), "The saved magnetic structure reopens through the real loader");
            tryCompare(Session.project, "calculating", false, 15000, "The reopened magnetic structure finishes calculating");
            verify(Session.save(), "The reopened magnetic structure saves through the real session");
            const after = SettingsProof.fileObservation(scratch, "structures/cosio.edi");
            const lines = before.text.split("\n"), saved = after.text.split("\n");
            const first = lines.findIndex((line, index) => line !== saved[index]);
            verify(after.base64 === before.base64, "The complete saved magnetic structure is byte-identical after reload and save; " +
                "first difference at line " + (first + 1) + ": " + JSON.stringify(lines[first]) + " became " + JSON.stringify(saved[first]));
        }
    }
    TestCase {
        id: legacy
        name: "LegacyStructurePersistence"
        when: windowShown
        property url scratch
        function init() {
            scratch = SettingsProof.copyProject(surface.fullReference);
            verify(Session.openProject(scratch), "The legacy regression pin opens through the actual project loader");
            tryCompare(Session.project, "calculating", false, 15000, "The legacy saved project's calculation finishes");
        }
        function cleanup() {
            Session.closeProject();
        }
        function test_legacy_saved_project_regression_pin_retains_bytes() {
            const structure = "structures/cosio.edi";
            const before = SettingsProof.fileObservation(surface.fullReference, structure);
            const projectBefore = SettingsProof.projectBytes(surface.fullReference);
            verify(!projectBefore.error, "The legacy-project witness reads every original project member");
            verify(before.exists && !before.error, "The byte-identity witness reads the original committed structure");
            // The calculated Cartesian zeros are written as 0 today, and every other byte stays.
            const expected = Qt.btoa(ExperimentText.exactZeros(before.text));
            verify(Session.save(), "The unchanged legacy project saves through the actual session");
            verify(SettingsProof.fileObservation(scratch, structure).base64 === expected, "Opening and saving a legacy structure preserves every byte outside its calculated Cartesian zeros");
            Session.closeProject();
            verify(Session.openProject(scratch), "The saved legacy project reopens through the actual loader");
            tryCompare(Session.project, "calculating", false, 15000, "The reopened legacy project finishes calculating");
            verify(Session.save(), "The reopened legacy project saves a second time");
            verify(SettingsProof.fileObservation(scratch, structure).base64 === expected, "Save and reload retain the structure bytes of the first save");
            const saved = SettingsProof.projectBytes(scratch);
            verify(!saved.error, "The saved legacy-project witness reads every project member");
            const beforeNames = Object.keys(projectBefore), savedNames = Object.keys(saved);
            const added = savedNames.filter(name => !beforeNames.includes(name));
            const removed = beforeNames.filter(name => !savedNames.includes(name));
            const experiment = "experiments/d20.edi";
            const changed = beforeNames.filter(name => name !== experiment && name !== structure && savedNames.includes(name) && saved[name] !== projectBefore[name]);
            verify(added.length === 0 && removed.length === 0 && changed.length === 0, "Legacy save/reload preserves every other member byte outside its two clock values; added [" + added.join(", ") + "]; removed [" + removed.join(", ") + "]; changed [" + changed.join(", ") + "]");
            // The experiment is of an older format and is written in today's (edi ADR-0129): what stands before its data
            // is in saved/d20-head.edi, and every data row stays.
            const head = SettingsProof.text(Qt.resolvedUrl("../../fixtures/legacy_structure_project/saved"), "d20-head.edi");
            const original = SettingsProof.text(surface.fullReference, experiment);
            const version = "_edi.schema_version 4\n";
            verify(head.length > 0 && original.includes(version), "The expected text of the saved experiment is read");
            verify(SettingsProof.text(scratch, experiment) === head + original.slice(original.indexOf(version) + version.length),
                   "Save writes the older experiment in today's names and order, with every value and data row kept in place");
        }
    }
}
