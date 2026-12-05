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
        if (dialog) {
            dialog.close();
            dialog.destroy();
        }
        dialog = null;
        Session.closeProject();
        Turn.end(selector, message => test.warn(message));
    }
    function cleanupTestCase() {
        app.destroy();
    }
    function openDialog(name = "f-cubic", k = "1/2,1/2,1/2") {
        const path = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/" + name));
        verify(Session.openProject(path), "The existing cubic parent fixture opens through the app loader");
        const index = Session.project.structureIndex("parent");
        dialog = popupFactory.createObject(app.contentItem, {
            project: Session.project,
            structureIndex: index,
            structure: Session.project.structureAt(index),
            initialK: k
        });
        verify(dialog !== null, "The production magnetic popup is created");
        dialog.open();
        verify(waitForRendering(dialog.contentItem), "The popup is rendered before toolbar input");
    }
    function control(name) {
        const result = Render.descendants(dialog.contentItem).find(item => item.objectName === name);
        verify(result !== undefined, "The production toolbar exposes " + name);
        return result;
    }
    function choose(combo, text) {
        const index = Array.from({
            length: combo.count
        }, (_, i) => combo.textAt(i)).indexOf(text);
        verify(index >= 0, "The selection menu offers " + text);
        const point = Ui.clickPoint(combo);
        verify(point !== null, "The selection control receives native pointer input");
        mouseClick(combo, point.x, point.y);
        tryCompare(combo.popup, "opened", true, 1000, "The menu opens from pointer input");
        const list = combo.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        const row = list.itemAtIndex(index);
        const target = Ui.clickPoint(row);
        verify(target !== null, "The requested arm count is a visible menu choice");
        mouseClick(row, target.x, target.y);
        tryCompare(combo.popup, "opened", false, 1000, "Choosing the count closes the menu");
    }
    function test_input_and_view_are_two_rendered_rows() {
        openDialog();
        const input = control("magnetic.inputRow");
        const view = control("magnetic.viewRow");
        verify(input.visible && view.visible, "Both magnetic toolbar rows are visible");
        verify(view.mapToItem(dialog.contentItem, 0, 0).y >= input.mapToItem(dialog.contentItem, 0, input.height).y, "The view controls appear below the input controls");
        verify(control("magnetic.kChip.0").visible, "The initial propagation vector is a visible chip");
        verify(control("magnetic.addK").visible && control("magnetic.addK").enabled, "The plus k action is available");
        verify(control("magnetic.arms").visible, "The arms selector is in the input row");
    }
    function test_two_arms_make_two_chips_and_issue_a_request() {
        openDialog();
        const before = dialog.graphRequest;
        choose(control("magnetic.arms"), "2");
        tryVerify(() => dialog.graphRequest > before, 3000, "Changing arm count requests a new graph");
        verify(control("magnetic.kChip.1").visible, "The second selected arm is shown as a chip");
        const remove = control("magnetic.kChip.1.remove");
        const point = Ui.clickPoint(remove);
        verify(point !== null, "The second arm has the existing remove control");
        const second = dialog.graphRequest;
        mouseClick(remove, point.x, point.y);
        tryVerify(() => dialog.graphRequest > second, 3000, "Removing an arm requests a new graph");
        verify(!Render.descendants(dialog.contentItem).some(item => item.objectName === "magnetic.kChip.1" && item.visible), "Removing the second arm leaves one visible chip");
    }
    function test_all_l_arms_are_four_distinct_chips() {
        openDialog();
        const before = dialog.graphRequest;
        choose(control("magnetic.arms"), "all");
        tryVerify(() => dialog.graphRequest > before, 3000, "Selecting all L arms requests a new graph");
        for (let i = 0; i < 4; ++i)
            verify(control("magnetic.kChip." + i).visible, "The cubic L star exposes every arm");
    }
    function test_view_filter_keeps_the_request() {
        openDialog("unlinked", "0,0,0");
        tryVerify(() => !dialog.busy && dialog.found !== null, 3000, "The gamma graph finishes before view filtering: " + dialog.refusal);
        const before = dialog.graphRequest;
        choose(control("magnetic.isotropy"), "Only");
        compare(dialog.graphRequest, before, "Filtering isotropy uses the already computed graph");
    }
}
