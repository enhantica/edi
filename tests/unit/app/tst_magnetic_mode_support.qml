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
                visible: test.selector.endsWith(":structure_kind")
                project: Session.project
                collapsed: false
            }
            MagneticAnalysisGroup {
                id: tools
                width: parent.width
                visible: test.selector.endsWith(":tools") || test.selector.endsWith("::test_coupled_add")
                project: Session.project
                structure: project?.currentStructure ?? null
                popupComponent: magneticPopup
                collapsed: false
            }
            SymmetryModesGroup {
                id: modes
                width: parent.width
                visible: structure !== null
                structure: Session.project?.currentStructure?.magnetic ? Session.project.currentStructure : null
            }
        }
        ParametersGroup {
            id: parameters
            width: host.width
            visible: test.showFree
            project: Session.project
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
        }
        function cleanup() {
            const dialogs = Probe.objectsWithProperty(host, "opened").concat(Probe.objectsWithProperty(host.contentItem, "opened"));
            for (const dialog of new Set(dialogs))
                if (dialog.opened && typeof dialog.close === "function")
                    dialog.close();
            showFree = false;
            Session.closeProject();
            Turn.end(selector, message => test.warn(message));
        }
        function tap(control) {
            tryVerify(() => control && control.enabled && Ui.exposed(control), 1000, "The real control is enabled and exposed: " + control?.objectName);
            const point = Ui.clickPoint(control);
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
        }
        function tableRow(expected, support = "1/2,0,0") {
            const table = findChild(modes, "symmetryModes.list");
            tryVerify(() => table?.headerItem, 1000, "The magnetic mode table renders its header");
            const rows = Probe.rows(modes.modes);
            const index = rows.findIndex(row => row.kind === "mode");
            verify(index >= 0, "The signed orbit supplies a rendered magnetic mode");
            const k = rows[index].k;
            compare(k, support, "The model role names the independently expected support");
            const headers = Render.cells(table.headerItem);
            const column = headers.findIndex(item => item.visible && String(item.text).trim() === "k support");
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
            verify(amplitude?.editable && amplitude.visible, "The rendered mode has an editable amplitude");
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

        function linkedProject(geometry, phase) {
            const prefix = "tests/fixtures/magnetic_type_iv/gui/";
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/note-above"));
            verify(SettingsProof.write(root, "structures/" + phase + ".edi", geometry), "The linked synthetic bank receives the independently specified phase");
            const bankPath = "experiments/bank.edi";
            const bank = SettingsProof.repoText(prefix + "note-above/" + bankPath);
            const gridHeader = "_data.intensity_meas_su\n";
            const grid = bank.indexOf(gridHeader) + gridHeader.length;
            verify(grid >= gridHeader.length, "The synthetic bank has a measured grid");
            verify(SettingsProof.write(root, bankPath, (bank.slice(0, grid) + bank.slice(grid).split("\n").slice(0, 3).join("\n") + "\n").replace("\nparent 1", "\n" + phase + " 1")), "Three measured points keep the amplitude eligible for Free");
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
                const table = Probe.visualObjectsNamed(structures, "structures.list")[0];
                verify(table, "The Crystal launcher renders its structure list");
                table.positionViewAtIndex(0, ListView.Contain);
                table.forceLayout();
                const kind = () => Probe.visualObjectsNamed(table, "structures.kind.0")[0];
                tryVerify(() => !!kind(), 1200, "The Crystal row supplies its real kind chooser");
                const selected = kind();
                compare(selected.textAt(1), "Magnetic", "The chooser offers Magnetic as its second kind");
                choice(selected, "Magnetic");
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
        function editAndReopen(root, support, count, structureExport = false) {
            host.requestActivate();
            const name = Session.project.currentStructure.name;
            const controls = tableRow(0, support);
            const editor = Ui.parameterPopup(test, controls.amplitude);
            const value = findChild(editor.contentItem, controls.amplitude.objectName + ".popup.value");
            verify(value && !value.readOnly, "The amplitude opens a writable value popup");
            Ui.focusParameter(test, value);
            keyClick(Qt.Key_A, Qt.ControlModifier);
            keyClick(Qt.Key_0);
            keyClick(Qt.Key_Period);
            keyClick(Qt.Key_7);
            keyClick(Qt.Key_5);
            keyClick(Qt.Key_Return);
            tryVerify(() => Math.abs(Probe.rows(modes.modes)[controls.index].amplitude - .75) < 1e-6, 1000, "Return commits the authored amplitude");
            if (editor.opened)
                keyClick(Qt.Key_Escape);
            const check = freeControl(name, false, count);
            tap(check);
            tryCompare(check, "checked", true, 1000, "The real Free box is checked");
            if (structureExport) {
                const native = Session.project.currentStructure.text.text;
                verify(SettingsProof.write(root, "structures/" + name + ".edi", native), "The actual Structure text writer saves the edited coupled amplitude and Free state");
            } else {
                verify(Session.save(), "The edited mode project saves on its normal path");
            }
            Session.closeProject();
            verify(Session.openProject(root), "The saved native project reopens");
            Session.project.currentStructureIndex = Session.project.structureIndex(name);
            showFree = false;
            tableRow(.75, support);
            freeControl(name, true, count);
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
            const rows = Probe.rows(modes.modes).filter(row => row.kind === "mode");
            verify(rows.length > 0 && rows.every(row => row.k === support), "The selected graph publishes coupled modes whose support contains both selected arms");
            tableRow(0, support);
        }

        function test_coupled_support() {
            const geometry = SettingsProof.repoText(coupledFixture).replace("data_coupled", "data_parent");
            const root = linkedProject(geometry, "parent");
            const child = Session.project.currentStructure;
            compare(child.magneticGroup.number_bns, "75.5", "The report control uses the independent fourfold domain");
            compare(child.setModeFamilies(["mag"]), "", "The signed Co domain enters the magnetic family");
            const rows = Probe.rows(modes.modes).filter(row => row.kind === "mode");
            compare(rows.length, 1, "The positive fourfold leaves one coupled axial mode");
            editAndReopen(root, coupledSupport, 1, true);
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
