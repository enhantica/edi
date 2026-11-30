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

TestCase {
    id: test
    name: "MagneticIsotropy"
    when: windowShown
    property var app
    property string selector: ""
    Component {
        id: windowFactory
        ApplicationWindow {
            width: 1400
            height: 1000
            visible: true
        }
    }
    function initTestCase() {
        app = windowFactory.createObject(null);
        verify(app && waitForRendering(app.contentItem), "The production magnetic dialog has a real rendered window");
    }
    function init() {
        selector = Turn.begin(test, Probe, message => test.warn(message));
    }
    function cleanup() {
        const dialog = popup();
        if (dialog)
            dialog.close();
        Session.closeProject();
        Turn.end(selector, message => test.warn(message));
    }
    function cleanupTestCase() {
        if (app)
            app.destroy();
    }
    function popup() {
        return Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.objectName === "structures.magneticPopup");
    }
    function openInput(name, unused) {
        const input = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/" + name));
        verify(Session.openProject(input), "The real engine opens the independent parent fixture");
    }
    function pcontrol(name) {
        const control = Render.descendants(popup().contentItem).find(item => item.objectName === name);
        verify(control !== undefined, "The production dialog exposes its declared toolbar control");
        return control;
    }
    Component {
        id: isotropyPopupFactory
        MagneticPopup {}
    }
    function openIsotropyPopup(name, k, allLevels = false) {
        // Navigation already has its own gates. This case opens the production dialog directly
        // with the real project and engine, keeping its measured scope to the line selector.
        openInput(name, false);
        const index = Session.project.structureIndex("parent");
        const dialog = isotropyPopupFactory.createObject(app.contentItem, {
            project: Session.project,
            structureIndex: index,
            structure: Session.project.structureAt(index),
            initialK: k,
            maximalOnly: !allLevels
        });
        verify(dialog !== null, "The line selector gate creates the real magnetic analysis dialog");
        dialog.open();
        tryVerify(() => !dialog.busy && dialog.found !== null, 3000, "The real engine supplies the line selector graph before pointer input");
        return dialog;
    }
    function chooseIsotropyLine(label) {
        const combo = pcontrol("magnetic.lines");
        const index = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).indexOf(label);
        verify(index >= 0 && combo.enabled, "The rendered line selector offers the requested mode");
        verify(waitForRendering(combo), "The line selector is drawn before native pointer input");
        const point = Ui.clickPoint(combo);
        verify(point !== null, "The line selector has an exposed pointer target");
        mouseClick(combo, point.x, point.y);
        tryCompare(combo.popup, "opened", true, 1000, "The native pointer opens the line mode menu");
        const list = combo.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 1000, "The requested line mode is a visible menu choice");
        const row = list.itemAtIndex(index);
        const target = Ui.clickPoint(row);
        mouseClick(row, target.x, target.y);
        tryCompare(combo.popup, "opened", false, 1000, "Choosing a line mode closes the real menu");
        tryCompare(combo.popup, "visible", false, 1000, "The closed line menu releases its native pointer surface");
    }
    function isotropyGraph() {
        const graph = Render.descendants(popup().contentItem).find(item => item.isotropyShown !== undefined && item.nodes !== undefined);
        verify(graph !== undefined, "The rendered graph exposes its isotropy line collection");
        return graph;
    }
    function test_isotropy_gamma_toggle_preserves_subgroups() {
        const dialog = openIsotropyPopup("unlinked", "0,0,0", true);
        const before = JSON.stringify(dialog.found.nodes);
        const graph = isotropyGraph();
        compare(dialog.isotropyMode, false, "Subgroups remains the default magnetic line mode");
        chooseIsotropyLine("Isotropy");
        tryCompare(graph, "isotropyMode", true, 1000, "The real toolbar switches the rendered graph to Isotropy");
        compare(graph.isotropyShown.length, 8, "The eight real Pnma gamma irreps have eight kernel lines");
        verify(pcontrol("magnetic.isotropyNote").visible && /arm/.test(pcontrol("magnetic.isotropyNote").text), "Isotropy visibly explains the single arm restriction");
        verify(graph.nodes.some(node => graph.isotropyOf(node).length === 0), "The all-level graph includes groups outside single irrep isotropy");
        for (let index = 0; index < graph.nodes.length; ++index)
            if (graph.isotropyOf(graph.nodes[index]).length === 0)
                verify(!dialog.selectable(index), "Groups without an isotropy direction are greyed and unavailable");
        chooseIsotropyLine("Subgroups");
        tryCompare(graph, "isotropyMode", false, 1000, "The real toolbar switches back to the original subgroup graph");
        compare(JSON.stringify(dialog.found.nodes), before, "Changing line modes preserves the entire existing subgroup result");
    }
    function test_isotropy_p1_fifth_has_two_parameter_line() {
        const dialog = openIsotropyPopup("note-unlinked", "1/5,0,0");
        chooseIsotropyLine("Isotropy");
        const graph = isotropyGraph();
        compare(graph.isotropyShown.length, 1, "An odd P1 fifth-cell has one translation-kernel isotropy line");
        const node = graph.nodes[graph.isotropyShown[0]];
        compare(node.bns, "1.1", "The P1 fifth-cell kernel is the unprimed translation group");
        verify(graph.isotropyOf(node).some(label => /a\s*,\s*b/.test(label)), "The line includes both real order parameter coordinates");
        verify(dialog.selectable(graph.isotropyShown[0]), "The translation kernel remains selectable in Isotropy mode");
    }
    function test_isotropy_refusal_preserves_subgroup_choice() {
        const dialog = openIsotropyPopup("unlinked", "0,0,0");
        const original = dialog.found;
        dialog.found = Object.assign({}, original, {
            isotropyRefusal: "injected bounded decomposition refusal"
        });
        chooseIsotropyLine("Isotropy");
        compare(isotropyGraph().isotropyShown.length, 0, "A refused irrep calculation draws no isotropy line");
        for (let index = 0; index < dialog.found.nodes.length; ++index)
            verify(!dialog.selectable(index), "An isotropy refusal greys every candidate group");
        verify(/injected bounded/.test(pcontrol("magnetic.isotropyNote").text), "The visible note explains the irrep refusal");
        chooseIsotropyLine("Subgroups");
        verify(dialog.found.nodes.some((node, index) => dialog.selectable(index)), "The same refused irrep result leaves ordinary subgroup selection available");
    }
}
