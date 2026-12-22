// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "AtomTypePopupFilter"
    when: windowShown
    property var app
    property var dialog
    property var field

    Component { id: windowFactory; Main {} }

    function init() {
        failOnWarning(/AtomTypeDialog\.qml.*binding loop/i);
        app = windowFactory.createObject(null, {width: 1280, height: 800, visible: true});
        verify(app !== null, "The Type search needs the actual Structure page");
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "The Type search receives keyboard input in its own window");
        const source = "../../../docs/user/cli/pd-neut-cwl_lbco-hrpt_start-2/project";
        verify(Session.openProject(Qt.resolvedUrl(source)), "Open a real neutron project for the Type dialog");
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, app, "group.atom_site");
        const cell = Ui.control(Probe, app, "atomSite.typeSymbol.0");
        dialog = Ui.openAtomType(test, app, cell);
        field = findChild(dialog.contentItem, "atomType.search");
        verify(field && field.visible, "The periodic-table dialog exposes its search field");
    }

    function cleanup() {
        field = dialog = null;
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
    }

    function search(text) {
        field.forceActiveFocus();
        tryCompare(field, "activeFocus", true, 2000, "The real Type search field receives keyboard input");
        verify(SettingsProof.type(field, text), "The Type search receives the typed query");
        tryCompare(field, "text", text, 2000, "The query appears in the search field");
    }

    function tile(symbol) {
        const selected = findChild(dialog.contentItem, "atomType.tile." + symbol);
        verify(selected && selected.visible, "The periodic table contains the " + symbol + " tile");
        return selected;
    }

    function test_atom_type_dialog_searches_isotopes() {
        compare(dialog.title, "Atom type", "The centered chooser has the approved title");
        verify(dialog.modal, "The atom type picker is modal");
        const boundary = dialog.parent;
        verify(boundary && Math.abs(dialog.x + (dialog.width - boundary.width) / 2) <= 1
               && Math.abs(dialog.y + (dialog.height - boundary.height) / 2) <= 1,
               "The atom type picker is centered over the app");
        search("7li");
        const lithium = tile("Li");
        const oxygen = tile("O");
        verify(lithium.opacity > oxygen.opacity, "A query for lithium-7 distinguishes lithium from an unrelated tile");
        const point = Ui.clickPoint(lithium);
        verify(point, "The matching lithium tile is clickable");
        mouseClick(lithium, point.x, point.y);
        let isotope;
        tryVerify(() => {
            isotope = findChild(dialog.contentItem, "atomType.isotope.7Li");
            return isotope && Ui.rendered(isotope);
        }, 2000, "The selected element visibly lists the published lithium-7 entry");
        const area = dialog.contentItem;
        verify(isotope.mapToItem(area, 0, 0).x > lithium.mapToItem(area, 0, 0).x
               && lithium.mapToItem(area, 0, 0).y > field.mapToItem(area, 0, 0).y,
               "The isotope table is to the right of the periodic table beneath the search");
        const cells = Render.texts(isotope).filter(item => item.visible && item.text !== "")
            .sort((left, right) => left.mapToItem(isotope, 0, 0).x - right.mapToItem(isotope, 0, 0).x);
        verify(cells.length > 1 && /^[1-9][0-9]*$/.test(cells[0].text),
               "The first visible column of the lithium-7 row is a positive row number");
        field.forceActiveFocus();
        keyClick(Qt.Key_Return);
        tryVerify(() => Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol === "7Li",
                  2000, "Enter applies the exact isotope to the atom site");
        tryCompare(dialog, "visible", false, 2000, "Choosing an isotope closes the centered picker");
    }

    function test_keyboard_selects_isotope_of_another_element() {
        const oxygen = tile("O");
        const point = Ui.clickPoint(oxygen);
        verify(point, "Oxygen is exposed as the starting element for keyboard selection");
        mouseClick(oxygen, point.x, point.y);
        tryVerify(() => Ui.rendered(findChild(dialog.contentItem, "atomType.isotope.O")), 2000,
                  "The isotope table shows oxygen before a lithium search");
        verify(!Ui.rendered(findChild(dialog.contentItem, "atomType.isotope.7Li")),
               "The starting element's table does not already display lithium-7");
        search("7li");
        keyClick(Qt.Key_Return);
        tryCompare(dialog, "visible", false, 2000, "Enter directly accepts the typed isotope");
        compare(Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol, "7Li",
                "Cross-element keyboard selection applies lithium-7 including its mass number");
    }

    function test_unknown_query_preserves_the_site_and_search_can_recover() {
        const before = Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol;
        const cerium = tile("Ce");
        const cobalt = tile("Co");
        const placement = [cerium.x, cerium.y, cobalt.x, cobalt.y, dialog.height];
        search("zzzunknownatom");
        verify(cerium.opacity < 1 && cobalt.opacity < 1, "An unmatched query visibly dims nonmatching elements");
        keyClick(Qt.Key_Return);
        compare(Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol, before,
                "Submitting an unmatched query preserves the existing atom type");
        verify(dialog.opened, "The chooser stays open so the unmatched query can be corrected");
        search("cerium");
        verify(cerium.opacity > cobalt.opacity, "The corrected full element name distinguishes the matching tile");
        compare([cerium.x, cerium.y, cobalt.x, cobalt.y, dialog.height], placement,
                "Filtering preserves periodic positions and the dialog height");
        keyClick(Qt.Key_Return);
        tryVerify(() => Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol === "Ce",
                  2000, "Enter applies the element selected by its full name");
    }
}
