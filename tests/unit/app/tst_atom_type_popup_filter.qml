// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import QtQuick.Controls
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
        openTypes("pd-neut-cwl_lbco-hrpt_start-2");
    }

    function openTypes(example) {
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/" + example + "/project")),
               "Open a real project for the Type dialog: " + example);
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, app, "group.atom_site");
        openDialog();
    }

    function openDialog() {
        dialog = Ui.openAtomType(test, app, Ui.control(Probe, app, "atomSite.typeSymbol.0"));
        field = findChild(dialog.contentItem, "atomType.search");
        verify(field && field.visible, "The periodic-table dialog exposes its search field");
    }

    function openXrayTypes() {
        dialog.close();
        tryCompare(dialog, "visible", false, 2000, "The neutron project's dialog closes first");
        Session.closeProject();
        openTypes("pd-xray-cwl_lif_single");
    }

    function siteType() {
        return Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol;
    }

    function enterTakes(text, type, message) {
        search(text);
        keyClick(Qt.Key_Return);
        tryVerify(() => siteType() === type, 2000, message);
        tryCompare(dialog, "visible", false, 2000, "Taking the typed text closes the picker: " + text);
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

    function chooseElement(symbol) {
        search(symbol);
        const item = tile(symbol);
        const point = Ui.clickPoint(item);
        verify(point, "The selected element's tile accepts a pointer click");
        mouseClick(item, point.x, point.y);
    }

    function publishedLength(key, real, imaginary) {
        let row;
        tryVerify(() => {
            row = findChild(dialog.contentItem, "atomType.isotope." + key);
            return row && Ui.rendered(row);
        }, 3000, "The chooser renders the isotope with a published length: " + key);
        const cells = Render.texts(row).filter(item => item.visible);
        verify(cells.some(item => item.text === row.length), "The isotope row paints its length on screen");
        const normalized = row.length.replace(/[\s\u202f]/g, "").replace(/−/g, "-");
        const parts = normalized.match(/^([+-]?\d+(?:\.\d+)?)(?:([+-]\d+(?:\.\d+)?)i)?$/);
        verify(parts, "The measured scattering length is displayed as a finite number");
        fuzzyCompare(Number(parts[1]), real, 1e-8, "The displayed real scattering length agrees with the publication");
        if (parts[2] !== undefined) {
            verify(imaginary !== undefined, "The picker displays an imaginary part only when a source publishes one");
            fuzzyCompare(Number(parts[2]), imaginary, 1e-8, "The displayed imaginary part equals the published value");
        }
    }

    function test_picker_displays_only_published_neutron_lengths() {
        // Gehlhaar et al. (2025), doi:10.1088/1361-648X/add3a6, gives the real Li values in fm.
        // Sears (1992), NIST's table of neutron scattering lengths, supplies the imaginary components.
        chooseElement("Li");
        publishedLength("6Li", 2.27, -0.261);
        publishedLength("7Li", -2.28);
        // Real part: ILL Neutron Data Booklet (2003), section 1.1, Table 2.
        chooseElement("Gd");
        publishedLength("155Gd", 13.8, -17.0);
        // Gehlhaar et al. (2026), doi:10.1088/1361-648X/ae1ec0, Table 9.
        // The study measures 148Sm. Its 144Sm input is a resonance-derived estimate.
        chooseElement("Sm");
        publishedLength("148Sm", 6.67);
        verify(!Array.from(dialog.structure.isotopes("Sm")).some(row => row.key === "144Sm"),
               "The default source leaves the estimated samarium-144 isotope out of the picker");
        const before = Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol;
        search("144sm");
        keyClick(Qt.Key_Return);
        verify(dialog.opened, "Typing an unsupported isotope leaves the chooser open");
        compare(Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol, before,
                "The typed refusal preserves the original type instead of falling back to natural samarium");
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
        const cells = Render.cells(isotope);
        verify(cells.length > 1 && Ui.rendered(cells[0]) && Ui.rendered(cells[1]),
               "The isotope table renders the row number and isotope in separate columns");
        compare(String(cells[0].text), "3", "Lithium-7 occupies the third row after natural lithium and lithium-6");
        compare(cells[1].text, "7Li", "The cell next to the row number names the requested isotope");
        tryVerify(() => cells[0].mapToItem(isotope, 0, 0).x < cells[1].mapToItem(isotope, 0, 0).x, 2000,
                  "The row number is to the left of the isotope");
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

    // Each symbol also begins other elements' symbols or names.
    function test_enter_chooses_the_exact_symbol_data() {
        return [
            {tag: "carbon", text: "C", symbol: "C", other: "Ca"},
            {tag: "hydrogen", text: "H", symbol: "H", other: "He"},
            {tag: "lower-case", text: "ce", symbol: "Ce", other: "Cs"}
        ];
    }

    function test_enter_chooses_the_exact_symbol(row) {
        search(row.text);
        tryCompare(tile(row.other), "opacity", 1, 2000, "The typed symbol also leaves " + row.other + " in the table");
        enterTakes(row.text, row.symbol, "Enter chooses the element whose exact symbol is typed");
    }

    function test_enter_takes_deuterium_while_another_element_is_shown() {
        enterTakes("d", "D", "Enter takes deuterium while the site's own element is shown");
    }

    function test_enter_takes_an_ion_while_another_element_is_shown_data() {
        return [{tag: "iron", text: "fe3+", type: "Fe3+"}, {tag: "oxygen", text: "o2-", type: "O2-"}];
    }

    function test_enter_takes_an_ion_while_another_element_is_shown(row) {
        openXrayTypes();
        enterTakes(row.text, row.type, "Enter takes the typed ion while lithium is shown");
    }

    function test_xray_isotope_is_taken_and_kept() {
        openXrayTypes();
        enterTakes("13C", "13C", "Enter takes an isotope the X-ray table lists no row for");
        openDialog();
        const ok = dialog.standardButton(Dialog.Ok);
        const point = Ui.clickPoint(ok);
        verify(point, "The dialog's OK button is clickable");
        mouseClick(ok, point.x, point.y);
        tryCompare(dialog, "visible", false, 2000, "OK closes the picker");
        compare(siteType(), "13C", "Opening the dialog and pressing OK keeps a type that has no row");
    }

    function test_enter_takes_no_element_from_an_ambiguous_text() {
        const before = siteType();
        search("ma");
        tryCompare(tile("Mg"), "opacity", 1, 2000, "The text begins the name Magnesium");
        tryCompare(tile("Mn"), "opacity", 1, 2000, "The text begins the name Manganese");
        keyClick(Qt.Key_Return);
        wait(0);
        compare(siteType(), before,
                "A text that is no symbol and leaves several elements chooses none of them");
        verify(dialog.opened, "The chooser stays open so the text can be completed");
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
