// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "ExampleProjects.js" as Examples
import "UiInteraction.js" as Ui

// A click on any cell makes its row the current one, and the button under the table acts on that row.
TestCase {
    id: test
    name: "DuplicateMarkedRow"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    function init() {
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The marked-row case requires the production window");
        appWindow.width = 1200;
        appWindow.height = 1000;
        verify(waitForRendering(appWindow.contentItem), "The window must render before input");
        verify(Examples.bundled(this, Session, "pd-neut-cwl_cosio-d20"), "An example with several atom sites must open");
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 10000, "The opened project must build its pages");
    }
    function cleanup() {
        Session.closeProject();
        appWindow.destroy();
        appWindow = null;
        wait(0);
    }
    function sites() {
        return Session.project.currentStructure.atomSites;
    }
    function table(name) {
        const list = Ui.find(Ui.page(appWindow), name, true);
        verify(list !== null, "The page must show its table: " + name);
        return list;
    }
    function label(index) {
        return table("atomSites.list").itemAtIndex(index).label;
    }
    function openSites() {
        Ui.click(this, Probe, appWindow, "appBar.tab.structure");
        Ui.click(this, Probe, appWindow, "sideBar.tab.basic");
        Ui.expandGroup(this, Probe, appWindow, "group.atom_site");
        verify(sites().count >= 3, "The structure must hold at least three atom sites");
    }
    function duplicateIsOf(index) {
        const count = sites().count;
        const source = label(index);
        Ui.scrollIntoView(Ui.find(Ui.page(appWindow), "atomSites.duplicate", true));
        Ui.click(this, Probe, appWindow, "atomSites.duplicate");
        tryCompare(sites(), "count", count + 1, 3000, "Duplicate must add exactly one atom site");
        const text = Session.project.currentStructure.text.text;
        verify(new RegExp("^" + source + "_\\S* ", "m").test(text), "Duplicate must copy the row last clicked, " + source);
    }
    function test_duplicate_data() {
        return [
            {
                tag: "nothing-clicked",
                cell: "",
                row: 0
            },
            {
                tag: "label",
                cell: "atomSite.label.",
                row: 2
            },
            {
                tag: "coordinate",
                cell: "atomSite.fractX.",
                row: 2
            }
        ];
    }
    function test_duplicate(data) {
        openSites();
        if (data.cell) {
            const name = data.cell + data.row;
            if (data.tag === "coordinate") {
                const popup = Ui.parameterPopup(this, findChild(table("atomSites.list").itemAtIndex(data.row), name));
                popup.close();
                tryCompare(popup, "visible", false, 2000, "The value window must close before the next click");
            } else {
                Ui.scrollIntoView(findChild(table("atomSites.list").itemAtIndex(data.row), name));
                Ui.click(this, Probe, appWindow, name);
            }
            compare(table("atomSites.list").markerRow, data.row, "The mark must stand on the clicked row");
        }
        duplicateIsOf(data.row);
    }
    function test_value_click_moves_the_slider() {
        for (const page of ["structure", "experiment", "analysis"])
            Ui.click(this, Probe, appWindow, "appBar.tab." + page);
        Ui.click(this, Probe, appWindow, "sideBar.tab.basic");
        const cell = findChild(table("parameters.list").itemAtIndex(4), "parameters.value.4");
        const parameter = cell.item;
        const popup = Ui.parameterPopup(this, cell);
        const list = table("parameters.list");
        tryCompare(list, "markerRow", 4, 2000, "A click on a value must mark its row");
        const slider = Ui.control(Probe, appWindow, "parameters.slider");
        fuzzyCompare(slider.value, parameter.value, 1e-6, "The slider must show the value of the clicked row");
        const editor = Ui.parameterValue(this, cell, popup);
        tryVerify(() => editor.activeFocus, 2000, "The value window must take the keyboard at once");
        const wanted = parameter.value * 1.001;
        keyClick(Qt.Key_A, Qt.ControlModifier);
        for (const letter of wanted.toFixed(4))
            keyClick(letter);
        keyClick(Qt.Key_Return);
        fuzzyCompare(parameter.value, wanted, 1e-3 * Math.abs(wanted), "Typing at once must reach the clicked value");
    }
    function test_label_typing_and_tab_stay() {
        openSites();
        const cell = findChild(table("atomSites.list").itemAtIndex(2), "atomSite.label.2");
        Ui.scrollIntoView(cell);
        Ui.click(this, Probe, appWindow, "atomSite.label.2");
        tryVerify(() => Ui.target(cell).activeFocus || cell.activeFocus, 2000, "A click on a label must give it the keyboard");
        keyClick(Qt.Key_A, Qt.ControlModifier);
        for (const letter of "Sz1")
            keyClick(letter);
        keyClick(Qt.Key_Tab);
        tryVerify(() => /^Sz1 /m.test(Session.project.currentStructure.text.text), 2000, "The typed label must land in the clicked row");
        const next = appWindow.activeFocusItem;
        verify(next !== null && !cell.activeFocus, "Tab must leave the label");
        keyClick(Qt.Key_Return);
        compare(label(2), "Sz1", "Enter after Tab must keep the typed label");
        compare(table("atomSites.list").markerRow, 2, "The mark must stay on the edited row");
        compare(next.objectName, "atomSite.fractX.2", "Tab must go on to the row's first coordinate");
    }
}
