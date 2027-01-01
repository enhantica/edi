// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "NativeTurn.js" as Turn
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

Item {
    id: surface
    width: 900
    height: 600

    Component {
        id: magneticPopup
        MagneticPopup {}
    }
    ApplicationWindow {
        id: host
        width: 900
        height: 600
        visible: true
        Column {
            width: host.width
            visible: !test.showFree
            StructuresGroup {
                id: structures
                width: parent.width
                visible: test.selector.endsWith("structure_kind") || test.showFirstDrawnStructure
                project: visible ? Session.project : null
                collapsed: false
            }
            MagneticAnalysisGroup {
                id: tools
                width: parent.width
                visible: test.selector.endsWith("tools") || test.selector.endsWith("::test_coupled_add")
                project: visible ? Session.project : null
                structure: project?.currentStructure ?? null
                popupComponent: magneticPopup
                collapsed: false
            }
            SymmetryModesGroup {
                id: modes
                width: parent.width
                visible: structure !== null
                structure: !test.showFree && Session.project?.currentStructure?.magnetic ? Session.project.currentStructure : null
            }
        }
        ParametersGroup {
            id: parameters
            width: host.width
            visible: test.showFree
            project: visible ? Session.project : null
            collapsed: false
        }
    }

    TestCase {
        id: test
        name: "MagneticModeSupport"
        when: windowShown
        property string selector: ""
        property bool showFree: false

        function init() {
            selector = Turn.begin(test, Probe, message => test.warn(message));
            // The shared native host names the row it gives; in an ordinary run Qt Test names the same row itself.
            if (selector === "")
                selector = name + "::" + qtest_results.functionName + (qtest_results.dataTag ? ":" + qtest_results.dataTag : "");
        }
        function cleanup() {
            const dialogs = Probe.objectsWithProperty(host, "opened").concat(Probe.objectsWithProperty(host.contentItem, "opened"));
            for (const dialog of new Set(dialogs))
                if (dialog.opened && typeof dialog.close === "function")
                    dialog.close();
            // Before: the next row began at once. After: once the closed window has faded out, as it takes clicks till then.
            tryVerify(() => !host.Overlay.overlay.visible, 2000, "Every closed window has left before the next row's input");
            showFree = false;
            Session.closeProject();
            // In an ordinary run no row was given, so none is handed back.
            if (Turn.permitPath(Qt.application.arguments) === "")
                selector = "";
            Turn.end(selector, message => test.warn(message));
        }
        function tap(control, point = null) {
            tryVerify(() => control && control.enabled && Ui.exposed(control), 1000, "The real control is enabled and exposed: " + control?.objectName);
            point = point ?? Ui.clickPoint(control);
            let delay = 0;
            for (let parent = control.parent; parent; parent = parent.parent)
                if (typeof parent.pressDelay === "number")
                    delay = Math.max(delay, parent.pressDelay + 1);
            mouseClick(control, point.x, point.y, undefined, undefined, delay);
        }
        function choice(combo, label) {
            const index = Array.from({
                length: combo.count
            }, (_, i) => combo.textAt(i)).indexOf(label);
            verify(index >= 0, "The live chooser offers " + label);
            tap(combo);
            const list = combo.popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            list.forceLayout();
            tap(list.itemAtIndex(index));
            tryVerify(() => !combo.popup || !combo.popup.visible, 2000, "The chooser closes before the next pointer input");
        }
        function chooseMagneticStructure(index) {
            const table = Probe.visualObjectsNamed(structures, "structures.list")[0];
            verify(table, "The Structure launcher renders its Crystal rows");
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const name = "structures.structure." + index;
            const chip = () => Probe.visualObjectsNamed(table, name)[0];
            tryVerify(() => !!chip(), 1200, "The Crystal row supplies its real Structure chip");
            const target = chip();
            const point = Ui.pointerAfterFrame(test, host, target);
            tap(target, point);
            const menu = findChild(chip(), name + ".menu");
            tryCompare(menu, "opened", true, 2000, "The Structure chip opens its dropdown");
            const magnetic = menu.itemAt(1);
            compare(magnetic?.objectName, name + ".option.magnetic", "The dropdown offers Magnetic as its second kind");
            compare(magnetic.text, "Magnetic", "The dropdown displays the Magnetic choice");
            tap(magnetic);
            const confirmation = () => Probe.objectsNamed(host, "structures.typeDialog.confirm").concat(Probe.objectsNamed(host.contentItem, "structures.typeDialog.confirm")).find(item => item.opened);
            tryVerify(() => !!confirmation(), 1500, "Choosing Magnetic opens the conversion confirmation");
            tap(confirmation().standardButton(Dialog.Ok));
        }
        function tableRow(expected, support = "1/2,0,0") {
            const table = findChild(modes, "symmetryModes.list");
            tryVerify(() => table?.headerItem, 1000, "The magnetic mode table renders its header");
            const rows = Probe.rows(modes.magneticModes);
            verify(rows.length > 0, "The signed orbit supplies a rendered magnetic mode");
            const index = 0;
            const k = rows[index].k;
            compare(k, support, "The model role names the independently expected support");
            const headers = Render.cells(table.headerItem);
            const column = headers.findIndex(item => item.visible && String(item.text).trim() === "k");
            verify(column >= 0, "The rendered mode table has a k support column");
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const row = table.itemAtIndex(index);
            verify(row?.visible, "The selected magnetic mode is rendered");
            const cell = Render.cells(row)[column];
            verify(cell?.visible, "The mode exposes its propagation support in the rendered table");
            compare(String(cell.text).replace(/\s/g, ""), support.replace(/\s/g, ""), "The k cell displays the expected support");
            fuzzyCompare(rows[index].amplitude, expected, 1e-6, "The mode keeps the authored amplitude");
            const amplitude = findChild(row, "symmetryMode.amplitude." + index);
            verify(amplitude?.item && amplitude.visible && amplitude.enabled && !amplitude.locked, "The rendered mode has an editable amplitude");
            return {
                amplitude,
                index
            };
        }
        function freeControl(child, free, count) {
            showFree = true;
            const table = Probe.visualObjectsNamed(parameters, "parameters.list")[0];
            verify(table?.visible, "The project renders its real Analysis parameter table");
            const filter = table.sourceModel;
            filter.clearFilters();
            filter.datablockFilter = "structure:" + child;
            filter.categoryFilter = "iso_magneticmode";
            const rows = Probe.rows(filter);
            compare(rows.length, count, "The active phase supplies the expected number of independent amplitudes");
            const index = rows.findIndex(row => row.parameter.value === .75);
            verify(index >= 0 && rows[index].blockName === child, "The edited amplitude belongs to the selected child");
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            const check = findChild(table.itemAtIndex(index), "parameters.free." + index);
            tryVerify(() => check?.enabled && check.visible, 1200, "The Analysis Free control is enabled for the amplitude");
            compare(check.checked, free, "The rendered Free box holds the saved state");
            return check;
        }
        readonly property string coupledFixture: "tests/fixtures/magnetic_k_set/coupled_p4.mcif"
        readonly property string coupledSupport: "1/2,0,0 + 0,1/2,0"

        function linkedProject(geometry, phase, points = 3) {
            const prefix = "tests/fixtures/magnetic_type_iv/gui/";
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/note-above"));
            verify(SettingsProof.write(root, "structures/" + phase + ".edi", geometry), "The linked synthetic bank receives the independently specified phase");
            const bankPath = "experiments/bank.edi";
            const bank = SettingsProof.repoText(prefix + "note-above/" + bankPath);
            const gridHeader = "_data.intensity_meas_su\n";
            const grid = bank.indexOf(gridHeader) + gridHeader.length;
            verify(grid >= gridHeader.length, "The synthetic bank has a measured grid");
            verify(SettingsProof.write(root, bankPath, (bank.slice(0, grid) + bank.slice(grid).split("\n").slice(0, points).join("\n") + "\n").replace("\nparent 1", "\n" + phase + " 1")), "The linked measured bank keeps the amplitude eligible for Free");
            verify(Session.openProject(root), "The focused project opens with its own three-point bank");
            return root;
        }
        function addSignedChild(route, group, coupled = false) {
            host.requestActivate();
            compare(Session.project.currentStructure.name, "parent", "The intended Crystal is current before Add");
            if (route === "tools") {
                const action = Probe.visualObjectsNamed(tools, "spaceGroup.magneticAnalysis")[0];
                verify(action?.enabled && action.visible, "The real Tools action is enabled");
                host.update();
                verify(waitForRendering(host.contentItem), "The Tools launcher is rendered before input");
                tap(action);
            } else {
                chooseMagneticStructure(0);
            }
            const popup = () => {
                const candidates = Probe.objectsNamed(host, "structures.magneticPopup").concat(Probe.objectsNamed(host.contentItem, "structures.magneticPopup"));
                return candidates.find(item => item.opened);
            };
            tryVerify(() => !!popup(), 1200, "The real launcher opens the magnetic graph");
            const dialog = popup();
            compare(dialog.structureIndex, 0, "The requested Crystal owns the popup");
            const k = findChild(dialog.contentItem, "magnetic.k");
            tryCompare(k, "enabled", true, 1800, "The initial graph finishes before k input");
            const labels = Array.from({
                length: k.count
            }, (_, i) => k.textAt(i));
            const halfAxes = coupled ? ["1/2,0,0", "0,1/2,0"] : ["1/2,0,0"];
            const label = labels.find(text => halfAxes.some(axis => text.replace(/\s/g, "").includes("(" + axis + ")")));
            verify(label, "The selector offers the independent half-axis among " + labels.join(" | "));
            choice(k, label);
            tryVerify(() => !dialog.busy && dialog.found, 1800, "The half-wave graph is published");
            if (coupled) {
                choice(findChild(dialog.contentItem, "magnetic.arms"), "all");
                tryVerify(() => !dialog.busy && dialog.found, 1800, "Both arms have a completed graph");
                const positive = dialog.members.map(member => member.replace(/-/g, "")).sort();
                compare(positive, ["0,1/2,0", "1/2,0,0"], "The two arms are quarter-turn peers modulo reciprocal translations");
            }
            choice(findChild(dialog.contentItem, "magnetic.parameters"), "Symmetry modes");
            tryVerify(() => dialog.symmetryModes && !dialog.busy && dialog.found?.irrepsFound,
                      15000, "The selected Symmetry modes publish the chosen wave's irreps");
            const signature = dialog.members.join(" + ");
            const node = dialog.found.nodes.findIndex(row => row.bns === group);
            verify(node >= 0, "The signed graph contains the independently expected BNS domain");
            tap(findChild(dialog.contentItem, "magnetic.listView"));
            const list = findChild(dialog.contentItem, "magnetic.list");
            const position = list.sourceModel.indexOf(node);
            verify(position >= 0, "The signed child is selectable in the graph list");
            list.positionViewAtIndex(position, ListView.Contain);
            list.forceLayout();
            const selected = findChild(list.itemAtIndex(position), "magnetic.row." + node);
            tap(selected);
            tryVerify(() => dialog.selected.includes(node), 900, "The selected graph member is checked by its real control");
            choice(findChild(dialog.contentItem, "magnetic.startMoments"), "Zero");
            tap(findChild(dialog.footer, "magnetic.add"));
            tryVerify(() => !dialog.visible, 2200, "Add publishes and closes the real popup");
            const child = Session.project.currentStructure;
            verify(child?.magnetic && child.name.endsWith("_" + group.replace(".", "_")), "Add leaves the new signed child current");
            compare(child.magneticGroup.number_bns, group, "Add publishes the selected magnetic group");
            compare(child.setModeFamilies(["mag"]), "", "The child enters magnetic mode editing");
            return signature;
        }
        function editAndReopen(root, support, count) {
            host.requestActivate();
            const name = Session.project.currentStructure.name;
            const controls = tableRow(0, support);
            const editor = Ui.parameterPopup(test, controls.amplitude);
            const value = Ui.parameterValue(test, controls.amplitude, editor);
            verify(value && !value.readOnly, "The amplitude opens a writable value popup");
            Ui.focusParameter(test, value);
            keyClick(Qt.Key_A, Qt.ControlModifier);
            keyClick(Qt.Key_0);
            keyClick(Qt.Key_Period);
            keyClick(Qt.Key_7);
            keyClick(Qt.Key_5);
            keyClick(Qt.Key_Return);
            tryVerify(() => Math.abs(Probe.rows(modes.magneticModes)[controls.index].amplitude - .75) < 1e-6, 1000, "Return commits the authored amplitude");
            if (editor.opened)
                keyClick(Qt.Key_Escape);
            const bank = Probe.rows(Session.project.experiments)[0].experiment;
            const linked = Probe.rows(bank.linkedStructures).find(row => row.structureId === name);
            verify(linked?.enabled, "The amplitude belongs to the active linked phase");
            const scale = linked.scale.value;
            const modeTable = findChild(modes, "symmetryModes.list");
            const modeFree = findChild(modeTable.itemAtIndex(controls.index), "symmetryMode.free." + controls.index);
            const check = modeFree?.visible && modeFree.enabled ? modeFree : freeControl(name, false, count);
            verify(check?.enabled && !check.checked, "The edited amplitude opens with Free available and clear");
            tap(check);
            tryCompare(check, "checked", true, 1000, "The real Free box is checked");
            Ui.saveProject(this, Session, "Ordinary Save validates, publishes and adopts the edited linked project");
            const savedBank = Probe.rows(Session.project.experiments)[0].experiment;
            const savedLink = Probe.rows(savedBank.linkedStructures).find(row => row.structureId === name);
            verify(savedLink?.enabled && savedLink.scale.value === scale, "The adopted bank keeps the edited child active at the original scale");
            Session.closeProject();
            verify(Session.openProject(root), "The saved native project reopens");
            Session.project.currentStructureIndex = Session.project.structureIndex(name);
            showFree = false;
            const reopened = tableRow(.75, support);
            const reopenedTable = findChild(modes, "symmetryModes.list");
            const reopenedFree = findChild(reopenedTable.itemAtIndex(reopened.index), "symmetryMode.free." + reopened.index);
            if (reopenedFree?.visible)
                compare(reopenedFree.checked, true, "The mode table shows the Free state restored from the native project");
            else
                freeControl(name, true, count);
            const reopenedBank = Probe.rows(Session.project.experiments)[0].experiment;
            const reopenedLink = Probe.rows(reopenedBank.linkedStructures).find(row => row.structureId === name);
            verify(reopenedLink?.enabled && reopenedLink.scale.value === scale, "The saved bank reopens with the same active child and scale");
        }

        function test_coupled_add() {
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/note-unlinked"));
            const fixture = SettingsProof.repoText(coupledFixture);
            const first = fixture.indexOf("data_parent_identity\n");
            verify(first >= 0, "The signed arithmetic control identifies its independent fourfold parent");
            const parent = fixture.slice(first, fixture.lastIndexOf("\n;")).replace("data_parent_identity", "data_parent") + "\n";
            verify(SettingsProof.write(root, "structures/parent.edi", parent), "The unlinked project receives the fourfold Crystal");
            verify(Session.openProject(root), "The fourfold Crystal opens for actual subgroup Add");
            const support = addSignedChild("tools", "75.5", true);
            const rows = Probe.rows(modes.magneticModes);
            verify(rows.length > 0 && rows.every(row => row.k === support), "The selected graph publishes coupled modes whose support contains both selected arms");
            tableRow(0, support);
        }

        function test_coupled_support() {
            const geometry = SettingsProof.repoText("tests/fixtures/magnetic_k_set/coupled_p4_mode.edi");
            const root = linkedProject(geometry, "parent", 1);
            const child = Session.project.currentStructure;
            compare(child.magneticGroup.number_bns, "75.5", "The prepared mode uses the independent fourfold domain");
            const rows = Probe.rows(modes.magneticModes);
            compare(rows.length, 1, "The positive fourfold leaves one coupled axial mode");
            editAndReopen(root, coupledSupport, 1);
        }
        function test_recordless_parent_handoff_data() {
            return [
                {
                    tag: "named-tools",
                    named: true,
                    route: "tools"
                },
                {
                    tag: "named-structure_kind",
                    named: true,
                    route: "structure_kind"
                },
                {
                    tag: "numeric-tools",
                    named: false,
                    route: "tools"
                },
                {
                    tag: "numeric-structure_kind",
                    named: false,
                    route: "structure_kind"
                }
            ];
        }
        function test_recordless_parent_handoff(data) {
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/note-unlinked"));
            const files = SettingsProof.emptyDirectory();
            const parent = `data_parent
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_space_group.it_number 1
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Co1 Co a .125 .25 .375 1 0 Biso
`;

            const source = SettingsProof.repoText("tests/fixtures/magnetic_pnma/doubled_c_numeric_parent.mcif");
            const input = data.named ? source.replace("_parent_space_group.IT_number 1", "_parent_space_group.name_H-M_alt 'P 1'\n_parent_space_group.IT_number 1") : source;
            verify(SettingsProof.write(root, "structures/parent.edi", parent), "The matching Crystal contains the independently authored parent site");
            verify(SettingsProof.write(root, "structures/other.edi", parent.replace("data_parent", "data_other").replace(".125 .25 .375", ".125 .25 .4")), "A matching metric alone does not determine the parent");
            verify(SettingsProof.write(files, "child.mcif", input), "The real Open action receives the recordless Type IV CIF");
            verify(Session.openProject(root), "The two independent Crystal rows open: " + Session.lastError);
            verify(Session.project.loadStructure(Qt.resolvedUrl(files + "/child.mcif")), "Edi admits the written magnetic child with an inferred wave");
            const child = Session.project.currentStructure;
            const expected = ["0,0,1/2"];
            const parentIndex = Session.project.structureIndex("parent");
            compare(Probe.rows(child.propagationVectors).map(row => row.vector), expected, "The half-child c translation gives one negative parent phase");
            const analysis = Session.project.magneticAnalysisInput(Session.project.currentStructureIndex);
            compare(analysis.parent, parentIndex, "Handoff resolves the parent by setting, metric and its actual site");
            compare(analysis.members, expected, "Handoff preserves the inferred ordered selection");
            host.requestActivate();
            if (data.route === "tools") {
                const action = Probe.visualObjectsNamed(tools, "spaceGroup.magneticAnalysis")[0];
                verify(action?.enabled, "Tools enables analysis for this child and its exact parent");
                host.update();
                verify(waitForRendering(host.contentItem), "The focused Tools launcher is rendered before input");
                tap(action);
            } else {
                chooseMagneticStructure(parentIndex);
            }
            const popup = () => Probe.objectsNamed(host, "structures.magneticPopup").concat(Probe.objectsNamed(host.contentItem, "structures.magneticPopup")).find(item => item.opened);
            tryVerify(() => !!popup(), 1200, "The selected launcher opens real magnetic analysis");
            compare(popup().structureIndex, parentIndex, "Magnetic analysis uses the same resolved parent");
            compare(popup().members, expected, "The selected launcher opens on the imported half-c wave");
            popup().close();
            compare(child.setModeFamilies(["mag"]), "", "The same parent frame supports magnetic mode construction");
            const magnetic = Probe.rows(modes.magneticModes);
            compare(magnetic.length, 3, "The one P1 orbit retains all three axial modes");
            verify(magnetic.every(row => row.k === expected[0]), "Each rendered mode keeps the inferred half-c support");
        }

        property bool showFirstDrawnStructure: false

        function test_first_drawn_structure_kind_opens() {
            verify(Session.openProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project")),
                "A saved Crystal supplies a Structure chip: " + Session.lastError);
            const name = "structures.structure.0";
            const chip = () => Probe.visualObjectsNamed(structures, name).find(item => item.visible);
            verify(!chip(), "The Structure chip begins hidden");
            try {
                Ui.pressFirstDrawn(test, host, chip, () => { showFirstDrawnStructure = true; }, name);
                const menu = findChild(chip(), name + ".menu");
                tryCompare(menu, "opened", true, 2000, "The first drawn Structure chip opens its dropdown");
                compare(menu.itemAt(1)?.objectName, name + ".option.magnetic",
                    "The dropdown shows the real Magnetic structure alternative");
            } finally {
                showFirstDrawnStructure = false;
            }
        }

        function test_round_trip_data() {
            return [
                {
                    tag: "tools"
                },
                {
                    tag: "structure_kind"
                }
            ];
        }
        function test_round_trip(data) {
            const primitive = "tests/fixtures/magnetic_type_iv/gui/note-unlinked/structures/parent.edi";
            const root = linkedProject(SettingsProof.repoText(primitive), "parent");
            const support = addSignedChild(data.tag, "1.3");
            editAndReopen(root, support, 3);
        }
    }
}
