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
    name: "MagneticKSet"
    when: windowShown
    property var app
    property var dialog: null
    property string selector: ""
    Component {
        id: windowFactory
        ApplicationWindow {
            width: 1400
            height: 1000
            visible: true
        }
    }
    Component {
        id: popupFactory
        MagneticPopup {}
    }
    function initTestCase() {
        app = windowFactory.createObject(null);
        verify(app && waitForRendering(app.contentItem), "The k selection runs in a rendered application window");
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
        app.destroy();
    }
    function openDialog(name = "nio", k = "1/2,1/2,1/2", members = []) {
        const family = name === "nio" || name === "cubic_order_choices" ? "magnetic_k_set" : "magnetic_type_iv";
        const folder = "../../fixtures/" + family + "/gui/" + name;
        const path = SettingsProof.copyProject(Qt.resolvedUrl(folder));
        verify(Session.openProject(path), "The existing cubic parent fixture opens through the app loader");
        const index = Session.project.structureIndex("parent");
        dialog = popupFactory.createObject(app.contentItem, {
            project: Session.project,
            structureIndex: index,
            structure: Session.project.structureAt(index),
            initialK: k,
            initialMembers: members
        });
        verify(dialog !== null, "The production magnetic popup is created");
        dialog.open();
        verify(waitForRendering(dialog.contentItem), "The popup is rendered before toolbar input");
        tryCompare(dialog, "opened", true, 1000, "The magnetic popup finishes opening before input");
    }
    function control(name) {
        const result = Render.descendants(dialog.contentItem).find(item => item.objectName === name);
        verify(result !== undefined, "The production toolbar exposes " + name);
        return result;
    }
    function choose(combo, text) {
        tryVerify(() => combo.enabled, 3000, "The initial graph finishes before toolbar input: " + dialog.refusal + " busy=" + dialog.busy + " pending=" + (dialog.pendingGraph !== null));
        const index = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).indexOf(text);
        verify(index >= 0, "The selection menu offers " + text);
        const point = Ui.clickPoint(combo);
        verify(point !== null, "The selection control receives native pointer input");
        mouseClick(combo, point.x, point.y);
        tryCompare(combo.popup, "opened", true, 2000, "The menu opens from pointer input");
        const list = combo.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        const row = list.itemAtIndex(index);
        const target = Ui.clickPoint(row);
        verify(target !== null, "The requested arm count is a visible menu choice");
        mouseClick(row, target.x, target.y);
        tryCompare(combo.popup, "visible", false, 1000, "Choosing the count finishes closing the menu before the next press");
    }
    function test_input_and_view_are_two_rendered_rows() {
        openDialog();
        const input = control("magnetic.inputRow");
        const view = control("magnetic.viewRow");
        verify(input.visible && view.visible, "Both magnetic toolbar rows are visible");
        verify(view.mapToItem(dialog.contentItem, 0, 0).y >= input.mapToItem(dialog.contentItem, 0, input.height).y, "The view controls appear below the input controls");
        verify(control("magnetic.k").visible, "The initial propagation vector is a visible chip");
        verify(control("magnetic.addK").visible, "The plus k action is available");
        verify(control("magnetic.arms").visible, "The arms selector is in the input row");
    }
    function test_two_arms_make_two_chips_and_issue_a_request() {
        openDialog();
        const before = dialog.graphRequest;
        choose(control("magnetic.arms"), "2");
        tryVerify(() => dialog.graphRequest > before, 3000, "Changing arm count requests a new graph");
        verify(control("magnetic.kChip.1").visible, "The second selected arm is shown as a chip");
        // The chips have no remove control of their own: the arms selector sets how many star arms are shown.
        verify(!Render.descendants(dialog.contentItem).some(item => item.objectName === "magnetic.kChip.1.remove" && item.visible), "A star arm chip has no remove control of its own");
        const second = dialog.graphRequest;
        choose(control("magnetic.arms"), "1");
        tryVerify(() => dialog.graphRequest > second, 3000, "Removing an arm requests a new graph");
        verify(!Render.descendants(dialog.contentItem).some(item => item.objectName === "magnetic.kChip.1" && item.visible), "Removing the second arm leaves one visible chip");
    }
    function test_all_l_arms_are_four_distinct_chips() {
        openDialog();
        const before = dialog.graphRequest;
        choose(control("magnetic.arms"), "all");
        tryVerify(() => dialog.graphRequest > before, 3000, "Selecting all L arms requests a new graph");
        for (let i = 0; i < 4; ++i)
            verify(control(i === 0 ? "magnetic.k" : "magnetic.kChip." + i).visible, "The cubic L star exposes every arm");
    }
    function chooseSymmetryModes() {
        choose(control("magnetic.parameters"), "Symmetry modes");
        tryVerify(() => dialog.symmetryModes && !dialog.busy && dialog.found?.irrepsFound,
                  15000, "The requested graph publishes its irreps in Symmetry modes");
    }
    function test_view_filter_keeps_the_request() {
        openDialog("unlinked", "0,0,0");
        tryVerify(() => !dialog.busy && dialog.found !== null, 3000, "The gamma graph finishes before view filtering: " + dialog.refusal);
        chooseSymmetryModes();
        const before = dialog.graphRequest;
        choose(control("magnetic.isotropy"), "Only");
        compare(dialog.graphRequest, before, "Filtering isotropy uses the already computed graph");
    }
    function test_cubic_order_choices_data() {
        return [
            {
                tag: "same_star",
                waves: ["1/2,0,0", "0,1/2,0"],
                bns: "12.64",
                first: ["mX5+"],
                coupled: ["mX1+", "mX3+"],
                restricted: false
            },
            {
                tag: "different_stars",
                waves: ["1/2,0,0", "0,1/2,0", "0,0,0"],
                bns: "12.58",
                first: ["mGM4+", "mX5+"],
                coupled: ["mGM4+", "mX1+", "mX3+"],
                restricted: true
            }
        ];
    }
    function orderLabels(row) {
        return (row.match(/m[A-Z][A-Z0-9]*[+-]?/g) ?? []).sort().join(" ");
    }
    function test_cubic_order_choices(data) {
        openDialog("cubic_order_choices", data.waves[0], data.waves);
        tryVerify(() => !dialog.busy && dialog.found !== null, 15000, "The cubic graph settles for the exact selected arms: " + dialog.refusal);
        chooseSymmetryModes();
        choose(control("magnetic.levels"), "All");
        const first = data.first.slice().sort().join(" ");
        const wanted = data.coupled.slice().sort().join(" ");
        const index = dialog.found.nodes.findIndex(node => node.bns === data.bns && node.isotropy.some(row => orderLabels(row) === first));
        verify(index >= 0, "The analytically specified signed class publishes its first order alternative");
        const choices = dialog.alternativesOf(index);
        const coupled = choices.find(row => orderLabels(row) === wanted);
        verify(coupled !== undefined, "The same class publishes the disjoint X order beside its first choice");
        dialog.toggle(index);
        const primary = control("magnetic.primary");
        const offered = Array.from({
            length: primary.count
        }, (_, row) => orderLabels(primary.textAt(row)));
        verify(offered.includes(first) && offered.includes(wanted), "Both analytic alternatives reach the primary selector");
        choose(primary, coupled);
        if (data.restricted)
            choose(control("magnetic.startMoments"), "chosen order only");
        const add = findChild(dialog.footer, "magnetic.add");
        verify(add !== null, "The dialog footer exposes Add for the chosen card");
        const press = Ui.clickPoint(add);
        verify(press !== null && add.enabled, "Add is available for the selected cubic choice");
        mouseClick(add, press.x, press.y);
        tryCompare(dialog, "opened", false, 8000, "Add publishes the selected magnetic structure");
        const child = Session.project.currentStructure;
        verify(child && child.magnetic && child.name !== "parent", "The added magnetic child is selected");
        const childName = child.name;
        const file = "structures/" + childName + ".edi";
        const directory = Session.projectDirectoryUrl(Session.projectLocation);
        Ui.saveProject(this, Session, "The chosen primary direction saves through the application");
        const written = SettingsProof.fileObservation(directory, file).text;
        const primaryRows = written.split("\n").filter(line => /\sprimary(?:\s|$)/.test(line));
        const actual = primaryRows.map(line => line.trim().split(/\s+/)[0].replace(/^['"]|['"]$/g, "").split("(")[0]);
        compare(actual.sort().join(" "), wanted, "The saved native child keeps exactly the selected primary blocks");
        compare(written.includes("_edi_k_selection.admits listed"), data.restricted, "The child saves the requested order restriction");
        Session.closeProject();
        verify(Session.openProject(directory), "The application reopens the saved magnetic choice");
        verify(Session.project.structureIndex(childName) >= 0, "The selected child is present after reopen");
    }
    function test_gamma_can_add_a_member_from_another_star() {
        openDialog("unlinked", "0,0,0");
        tryVerify(() => !dialog.busy && dialog.found !== null, 3000, "The gamma graph finishes before adding another star");
        const add = control("magnetic.addK");
        verify(add.enabled, "Gamma can add a nonzero member from another star");
        const point = Ui.clickPoint(add);
        verify(point !== null, "The plus k action has a rendered pointer target");
        mouseClick(add, point.x, point.y);
        const extra = control("magnetic.kChip.1");
        verify(extra.visible, "The additional member uses the existing k-chip control");
        const options = Array.from({
            length: extra.count
        }, (_, i) => extra.textAt(i));
        verify(options.some(text => text.includes("1/2") || text === "Other"), "The additional chip offers a member outside the gamma star");
    }
    function test_chosen_order_uses_the_existing_start_selector() {
        openDialog("unlinked", "0,0,0");
        tryVerify(() => !dialog.busy && dialog.found !== null, 3000, "The real graph supplies a primary class before choosing a restricted start");
        chooseSymmetryModes();
        const cards = Render.descendants(control("magnetic.graph")).filter(item => item.visible && /^magnetic\.node\.\d+$/.test(item.objectName));
        const card = cards.find(item => (dialog.found.nodes[item.index].isotropy ?? []).length > 0);
        verify(card !== undefined, "The independent Pnma parent has a visible gamma primary class");
        Ui.scrollIntoView(card);
        const face = findChild(card, card.objectName + ".card");
        tryVerify(() => Ui.exposed(face), 1000, "The selected class card is exposed after scrolling");
        const point = Ui.clickPoint(face);
        verify(point !== null, "The primary group card accepts native pointer selection");
        mouseClick(face, point.x, point.y);
        const start = control("magnetic.startMoments");
        const options = Array.from({
            length: start.count
        }, (_, i) => start.textAt(i));
        const restricted = options.find(text => text.toLowerCase() === "chosen order only");
        verify(restricted !== undefined, "The existing start selector offers chosen order only");
        choose(start, restricted);
        verify(start.displayText.toLowerCase().includes("chosen order only"), "The selected restricted start remains visible in the existing toolbar");
    }
}
