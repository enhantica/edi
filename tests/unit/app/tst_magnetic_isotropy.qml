import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EasyApplication.Gui.Style as Style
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
    property var dialog: null
    property string originalTooltipLevel
    property int originalTooltipDelay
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
        originalTooltipLevel = Preferences.toolTipLevel;
        originalTooltipDelay = Preferences.toolTipDelay;
        Preferences.toolTipLevel = "All";
        Preferences.toolTipDelay = 0;
        app = windowFactory.createObject(null);
        verify(app && waitForRendering(app.contentItem), "The production magnetic dialog has a real rendered window");
    }
    function init() {
        selector = Turn.begin(test, Probe, message => test.warn(message));
    }
    function cleanup() {
        if (dialog)
            dialog.close();
        dialog = null;
        Session.closeProject();
        Turn.end(selector, message => test.warn(message));
    }
    function cleanupTestCase() {
        Preferences.toolTipLevel = originalTooltipLevel;
        Preferences.toolTipDelay = originalTooltipDelay;
        if (app)
            app.destroy();
    }
    function openInput(name) {
        const input = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/" + name));
        verify(Session.openProject(input), "The real engine opens the independent parent fixture");
    }
    function pcontrol(name) {
        const control = Render.descendants(dialog.contentItem).find(item => item.objectName === name);
        verify(control !== undefined, "The production dialog exposes its declared toolbar control");
        return control;
    }
    Component {
        id: isotropyPopupFactory
        MagneticPopup {}
    }
    function openIsotropyPopup(name, k, allLevels = false) {
        // Navigation already has its own gates. This case opens the production dialog directly
        // with the real project and engine, keeping its measured scope to the isotropy filter.
        openInput(name);
        const index = Session.project.structureIndex("parent");
        dialog = isotropyPopupFactory.createObject(app.contentItem, {
            project: Session.project,
            structureIndex: index,
            structure: Session.project.structureAt(index),
            initialK: k,
            maximalOnly: !allLevels
        });
        verify(dialog !== null, "The isotropy filter gate creates the real magnetic analysis dialog");
        dialog.open();
        tryVerify(() => !dialog.busy && dialog.found !== null, 3000, "The real engine supplies the magnetic group graph before pointer input");
        // The dialog opens on Moments and searches irreps only once Symmetry modes is chosen (the owner, 2026-12-10).
        chooseIn("magnetic.parameters", "Symmetry modes");
        tryVerify(() => dialog.symmetryModes && !dialog.busy && dialog.found?.irrepsFound, 15000, "The selected Symmetry modes supply the graph's irreps");
        return dialog;
    }
    function chooseIsotropyFilter(label) {
        chooseIn("magnetic.isotropy", label);
    }
    function chooseIn(name, label) {
        const combo = pcontrol(name);
        const index = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).indexOf(label);
        verify(index >= 0 && combo.enabled, "The rendered isotropy filter offers the requested mode");
        verify(waitForRendering(combo), "The isotropy filter is drawn before native pointer input");
        const point = Ui.clickPoint(combo);
        verify(point !== null, "The isotropy filter has an exposed pointer target");
        mouseClick(combo, point.x, point.y);
        tryCompare(combo.popup, "opened", true, 1000, "The native pointer opens the filter choice menu");
        const list = combo.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index) && Ui.exposed(list.itemAtIndex(index)), 1000, "The requested filter choice is a visible menu choice");
        const row = list.itemAtIndex(index);
        const target = Ui.clickPoint(row);
        mouseClick(row, target.x, target.y);
        tryCompare(combo.popup, "opened", false, 1000, "Choosing a filter choice closes the real menu");
        tryCompare(combo.popup, "visible", false, 1000, "The closed line menu releases its native pointer surface");
    }
    function press(item) {
        verify(item, "The requested pointer control exists in the dialog");
        tryVerify(() => Ui.exposed(item), 1000, "The rendered control has a reachable pointer target: " + item.objectName);
        const point = Ui.clickPoint(item);
        mouseClick(item, point.x, point.y);
    }
    function movePointer(item) {
        tryVerify(() => Ui.exposed(item), 1000, "The pointer target is exposed after dialog layout");
        const point = Ui.clickPoint(item);
        mouseMove(item, point.x, point.y);
    }
    function cards(graph) {
        return Render.descendants(graph).filter(item => item.visible && /^magnetic\.node\.\d+$/.test(item.objectName));
    }
    function visibleEdges(graph) {
        return Render.descendants(graph).filter(item => item.visible && item.corners !== undefined && item.corners.length >= 2);
    }
    function tooltip(owner, matches, requirement) {
        const point = Ui.clickPoint(owner);
        verify(point && TooltipClock.movePointer(owner, point.x, point.y), "The native pointer reaches the rendered tooltip owner");
        tryVerify(() => SettingsProof.tooltipObjects(owner).some(tip => TooltipClock.isTooltip(tip) && tip.requested && tip.visible && tip.contentItem && Render.texts(tip.contentItem).some(label => matches(label.text))), 1000, requirement);
    }
    function verifyFilterTooltip(combo, mode) {
        const expected = ["isotropy: " + mode, "Any: every magnetic group", "Only: isotropy subgroups of one irrep on ±k", "One-dimensional irreps give maximal groups only; lower levels need a 2D or larger irrep"].join("\n");
        tooltip(combo, text => text === expected, "The filter tooltip shows its current choice and the three isotropy rules on four lines");
    }
    function listRows() {
        return Array.from(pcontrol("magnetic.list").sourceModel).sort((a, b) => a - b);
    }
    function test_isotropy_gamma_toggle_preserves_subgroups() {
        openIsotropyPopup("unlinked", "0,0,0", true);
        const before = JSON.stringify(dialog.found.nodes);
        const graph = pcontrol("magnetic.graph");
        const combo = pcontrol("magnetic.isotropy");
        const all = cards(graph);
        const indices = nodes => nodes.map(card => card.index).sort((a, b) => a - b);
        const kernels = all.filter(card => (dialog.found.nodes[card.index].isotropy ?? []).length > 0);
        const expected = indices(kernels);
        compare(combo.shownIndex, 0, "The magnetic dialog starts with isotropy Any");
        compare(all.length, dialog.found.nodes.length, "Any shows the entire unfiltered group result");
        compare(kernels.length, 8, "The eight real Pnma gamma irreps have eight kernel cards");
        const grey = all.find(card => !expected.includes(card.index) && Render.texts(card).some(label => /⊕/.test(label.text)));
        verify(grey, "Pnma includes a group requiring multiple irreps together");
        const explanation = Render.texts(grey).find(label => /⊕/.test(label.text));
        compare(String(explanation.color), String(Style.Colors.themeForegroundDisabled), "A group requiring multiple irreps uses the disabled label colour");
        verifyFilterTooltip(combo, "Any");
        verify(!findChild(dialog.contentItem, "magnetic.isotropyNote"), "The filter explanation has no standalone note in the dialog body");
        Ui.scrollIntoView(grey);
        tooltip(grey, text => /its moments need.*⊕.*together/.test(text), "The hovered grey card explains which irreps its moments need together");

        chooseIsotropyFilter("Only");
        tryCompare(combo, "shownIndex", 1, 1000, "Pointer input selects the Only filter");
        verifyFilterTooltip(combo, "Only");
        compare(indices(cards(graph)), expected, "Only hides every nonkernel card from the graph");
        const notes = Render.texts(graph).filter(label => /^magnetic\.levelNote\.\d+$/.test(label.objectName));
        compare(notes.length, 1, "The hidden lower levels are represented by one empty level");
        const note = notes[0];
        Ui.scrollIntoView(note);
        verify(Ui.rendered(note), "The empty level visibly explains the missing groups");
        compare(note.text, "No isotropy subgroups below maximal at Γ: every irrep is one-dimensional, so its isotropy subgroup is maximal", "The empty level explains why the Γ irreps give maximal isotropy subgroups only");
        verify(!dialog.selectable(grey.index), "A group hidden by Only cannot be selected");
        press(pcontrol("magnetic.listView"));
        tryCompare(dialog, "listMode", true, 1000, "The native view control opens the group list");
        compare(listRows(), expected, "The list hides the same nonkernel groups under Only");
        chooseIsotropyFilter("Any");
        compare(listRows(), indices(all), "The Any filter restores every group in the list");
        press(pcontrol("magnetic.graphView"));
        tryCompare(dialog, "listMode", false, 1000, "The graph view reopens through the toolbar");
        compare(indices(cards(graph)), indices(all), "The Any filter restores every card in the graph");
        compare(JSON.stringify(dialog.found.nodes), before, "Filtering preserves the complete underlying subgroup result");
    }
    function test_isotropy_p1_fifth_has_two_parameter_line() {
        openIsotropyPopup("note-unlinked", "1/5,0,0");
        const graph = pcontrol("magnetic.graph");
        const candidates = cards(graph);
        compare(candidates.length, 1, "An odd P1 fifth-cell has one translation-kernel card");
        const card = candidates[0];
        compare(dialog.found.nodes[card.index].bns, "1.1", "The P1 fifth-cell kernel is the unprimed translation group");
        // ADR-0078 uses the explicit fallback for a k point without a published ISO-IR label.
        tryVerify(() => Render.texts(card).some(label => /^Label unavailable\s*\(a\s*,\s*b\)$/.test(Probe.plainText(label.text))), 1000, "The P1 fifth-cell card reports its unpublished label and both real order parameter coordinates");
        compare(visibleEdges(graph).length, 0, "Idle magnetic cards have no permanent connecting lines");
        Ui.scrollIntoView(card);
        movePointer(card);
        tryCompare(graph, "shownNode", card.index, 1000, "Hovering the kernel shows its lineage");
        const edges = visibleEdges(graph);
        compare(edges.length, 1, "Hover shows one edge connecting the kernel to its parent");
        compare(String(edges[0].data[0].strokeColor), String(Style.Colors.themeAccent), "The visible lineage edge uses the theme accent colour");
        const pin = findChild(card, card.objectName + ".pin");
        press(pin);
        movePointer(pcontrol("magnetic.isotropy"));
        compare(graph.pinned, card.index, "The clicked pin holds the kernel after the pointer leaves");
        compare(visibleEdges(graph).length, 1, "The pinned kernel retains its parent edge");
        keyClick(Qt.Key_Escape);
        tryCompare(graph, "pinned", -1, 1000, "Escape clears the pin before closing the dialog");
        compare(visibleEdges(graph).length, 0, "The parent edge disappears after clearing the pin");
        chooseIsotropyFilter("Only");
        verify(card.visible && dialog.selectable(card.index), "Only retains the translation kernel as a selectable group");
    }
    function test_isotropy_refusal_preserves_subgroup_choice() {
        openIsotropyPopup("unlinked", "0,0,0");
        const original = dialog.found;
        const graph = pcontrol("magnetic.graph");
        const count = cards(graph).length;
        dialog.found = Object.assign({}, original, {
            isotropyRefusal: "injected bounded decomposition refusal"
        });
        const combo = pcontrol("magnetic.isotropy");
        tryCompare(combo, "enabled", false, 1000, "A refused decomposition disables the isotropy filter");
        compare(combo.shownIndex, 0, "A refused decomposition leaves Any as the shown filter");
        verify(/injected bounded decomposition refusal/.test(combo.baseToolTip), "The filter tooltip explains why irreps were unavailable");
        compare(cards(graph).length, count, "The refusal leaves all ordinary subgroup cards visible");
        const available = cards(graph).find(card => dialog.selectable(card.index));
        verify(available, "At least one ordinary subgroup remains selectable after refusal");
        Ui.scrollIntoView(available);
        const target = findChild(available, available.objectName + ".card");
        press(target);
        verify(dialog.selected.includes(available.index), "Clicking an ordinary subgroup still selects it after refusal");
    }
}
