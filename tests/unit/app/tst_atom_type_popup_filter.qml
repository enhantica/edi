// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import QtQuick.Controls
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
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
        verify(Session.openProject(ExampleRoots.fixedUrl(example + "/project")),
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

    function rowTexts(row) {
        return Render.texts(row).filter(item => Ui.rendered(item));
    }

    function isotopeRow(key) {
        let row;
        tryVerify(() => {
            row = findChild(dialog.contentItem, "atomType.isotope." + key);
            return row && Ui.rendered(row) && Ui.clickPoint(row);
        }, 2000, "The chosen element's table shows a row to click: " + key);
        return row;
    }

    function checkCurrentIsotope(key, position) {
        const table = findChild(dialog.contentItem, "atomType.isotopes");
        const row = isotopeRow(key);
        const savedTheme = Style.Colors.theme;
        try {
            for (const theme of [Style.Colors.LightTheme, Style.Colors.DarkTheme]) {
                Style.Colors.theme = theme;
                tryCompare(table, "markerRow", position, 2000, "The chosen isotope owns the table's current row");
                app.update();
                verify(waitForRendering(app.contentItem), "The current isotope paints in the selected theme");
                const bars = Render.descendants(table).filter(item => item.objectName === "currentRowBar" && item.visible);
                compare(bars.length, 1, "Exactly one visible accent bar marks the isotope");
                fuzzyCompare(bars[0].mapToItem(table, 0, 0).y, row.mapToItem(table, 0, 0).y, 0.5,
                    "The visible bar aligns with the chosen isotope row");
                tryCompare(bars[0], "color", Style.Colors.themeAccent, 2000,
                    "The visible bar uses the current theme's accent");
                for (const [index, isotope] of ["Li", "6Li", "7Li"].entries()) {
                    const number = Render.cells(isotopeRow(isotope))[0];
                    verify(number && number.marksCurrentRow, "Each lithium type has its actual row-number cell");
                    compare(String(number.text), String(index + 1), "Each lithium type keeps its numbered position");
                    tryVerify(() => number.font.bold === (index === position) &&
                        (String(number.color) === String(Style.Colors.themeAccent)) === (index === position),
                        2000, "Only the chosen isotope number is bold and accented");
                }
            }
        } finally {
            Style.Colors.theme = savedTheme;
        }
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

    // Normal uranium of the IUPAC commission on isotopic abundances (CIAAW), in percent.
    function test_uranium_isotopes_show_their_abundances() {
        chooseElement("U");
        for (const [key, percent] of [["234U", "0.0054"], ["235U", "0.7204"], ["238U", "99.2742"]])
            compare(String(Render.cells(isotopeRow(key))[1].text), percent, "The row gives the abundance of " + key);
    }

    // The real parts are Rauch and Waschkowski's (2003), ILL Neutron Data Booklet, section 1.1, Table 2. Sears (1992)
    // publishes an imaginary part for In, -0.0539 fm, his smallest, and none for H and N.
    function test_imaginary_part_that_rounds_to_zero_is_left_out() {
        for (const [symbol, real, imaginary] of [["In", 4.065, -0.0539], ["H", -3.7409], ["N", 9.36]]) {
            chooseElement(symbol);
            publishedLength(symbol, real, imaginary);
            compare(/i$/.test(isotopeRow(symbol).length), imaginary !== undefined,
                    "The row shows an imaginary part only where one is published: " + symbol);
        }
        // No published part rounds to 0.00, so the rule itself is asked with authored values.
        for (const small of [-0.004, 0.004, 0])
            compare(dialog.lengthText(6.65, small), "6.65", "An imaginary part that rounds to 0.00 is left out: " + small);
        verify(/0\.006i$/.test(dialog.lengthText(6.65, -0.006)), "An imaginary part that rounds to 0.01 is shown");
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
        const before = siteType();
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
        verify(dialog.opened && siteType() === before, "A click on a tile only shows the element's isotopes");
        const names = () => rowTexts(isotope).filter(item => /Li$/.test(item.text));
        const number = Render.cells(isotope)[0];
        verify(number && Ui.rendered(number), "The isotope table renders the row number in a column of its own");
        compare(String(number.text), "3", "Lithium-7 occupies the third row after natural lithium and lithium-6");
        tryVerify(() => names().length === 1 && names()[0].text === "\u2077Li", 2000,
                  "The row names the requested isotope once, with its mass number raised");
        const start = item => item.mapToItem(isotope, 0, 0).x;
        const name = names()[0];
        verify(start(number) < start(name), "The row number is to the left of the isotope");
        verify(rowTexts(isotope).filter(item => /\d/.test(item.text) && item !== number && item !== name)
               .every(item => start(item) > start(name)), "The isotope's numbers are to the right of its name");
        const natural = findChild(dialog.contentItem, "atomType.isotope.Li");
        verify(rowTexts(natural).some(item => item.text === "natural"), "The mixture's row is called natural");
        field.forceActiveFocus();
        keyClick(Qt.Key_Return);
        tryVerify(() => Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol === "7Li",
                  2000, "Enter applies the exact isotope to the atom site");
        tryCompare(dialog, "visible", false, 2000, "Choosing an isotope closes the centered picker");
        tryVerify(() => Session.project.readyForEdit(), 5000, "The keyboard selection settles before the picker reopens");
        openDialog();
        checkCurrentIsotope("7Li", 2);

        const clicked = isotopeRow("6Li");
        const click = Ui.clickPoint(clicked);
        mouseClick(clicked, click.x, click.y);
        tryCompare(dialog, "visible", false, 2000, "Clicking another isotope accepts it through the real picker");
        compare(siteType(), "6Li", "The pointer selects lithium-6");
        tryVerify(() => Session.project.readyForEdit(), 5000, "The pointer selection settles before the picker reopens");
        openDialog();
        checkCurrentIsotope("6Li", 1);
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
        compare(dialog.standardButtons, Dialog.Cancel, "Cancel is the only button: a click on a row takes it");
        const cancel = dialog.standardButton(Dialog.Cancel);
        const point = Ui.clickPoint(cancel);
        verify(point, "The dialog's Cancel button is clickable");
        mouseClick(cancel, point.x, point.y);
        tryCompare(dialog, "visible", false, 2000, "Cancel closes the picker");
        compare(siteType(), "13C", "Opening the dialog and leaving it keeps a type that has no row");
    }

    function test_one_click_on_an_isotope_takes_it() {
        chooseElement("Li");
        const row = isotopeRow("6Li");
        const point = Ui.clickPoint(row);
        mouseClick(row, point.x, point.y);
        tryCompare(dialog, "visible", false, 2000, "One click on an isotope closes the picker");
        compare(siteType(), "6Li", "One click on an isotope gives the site that isotope");
    }

    function test_double_click_on_a_tile_takes_the_element() {
        const item = tile("Ce");
        const point = Ui.clickPoint(item);
        verify(point, "The element's tile accepts a pointer click");
        mouseDoubleClickSequence(item, point.x, point.y);
        tryCompare(dialog, "visible", false, 2000, "A double click on a tile closes the picker");
        compare(siteType(), "Ce", "A double click on a tile gives the site the natural element");
    }

    function itemCount(item) {
        return Array.from(item.children).reduce((sum, child) => sum + itemCount(child), 1);
    }

    // What one drawn frame holds: the names in view in the isotope table, and the sizes of the table and the window.
    function isotopeFrame(table) {
        // A row whose middle is out of view shows no text.
        const inView = row => {
            const middle = row.mapToItem(table, 0, row.height / 2).y;
            return row.visible && row.opacity > 0 && middle > 0 && middle < table.height;
        };
        const names = Array.from(table.contentItem.children)
            .filter(row => row.objectName.startsWith("atomType.isotope.") && inView(row))
            .map(row => rowTexts(row).find(item => /[A-Z][a-z]?$/.test(item.text) && item.opacity > 0)?.text ?? "");
        return {names: names, sizes: [table.width, table.height, dialog.width, dialog.height]};
    }

    // edi ADR-0151 point 3: another element changes the rows in place, in a table of one height.
    function test_changing_the_element_keeps_the_table_filled_and_its_size() {
        const table = findChild(dialog.contentItem, "atomType.isotopes");
        verify(table && table.visible, "The dialog shows the isotope table");
        // Long and short lists in turn: a short one after a long one scrolled to its end is where rows can go missing.
        const elements = ["Sn", "O", "Xe", "Co", "U", "Li", "Gd", "Na", "Ca", "La"];
        const frames = [];
        const look = () => frames.push(isotopeFrame(table));
        const show = symbol => {
            table.positionViewAtEnd();
            const item = tile(symbol);
            const point = Ui.clickPoint(item);
            verify(point, "The tile accepts a pointer click: " + symbol);
            const drawn = frames.length;
            mouseClick(item, point.x, point.y);
            tryVerify(() => frames.length > drawn + 1, 2000, "The window is drawn again after a click on " + symbol);
            tryVerify(() => Ui.rendered(findChild(dialog.contentItem, "atomType.isotope." + symbol)), 2000,
                      "The table shows the natural element of the clicked tile: " + symbol);
            compare(siteType(), before, "Looking through the elements leaves the site's type");
        };
        const before = siteType();
        const sizes = isotopeFrame(table).sizes;
        app.frameSwapped.connect(look);
        try {
            const counts = [];
            for (let round = 0; round < 3; ++round) {
                elements.forEach(show);
                wait(0); // rows taken away are deleted by the event loop
                counts.push(itemCount(dialog.contentItem));
            }
            verify(frames.length >= 2 * 3 * elements.length, "Every change of the element is seen in drawn frames");
            compare(frames.filter(frame => frame.names.length === 0 || frame.names.some(name => name === "")).length, 0,
                    "No drawn frame has an empty isotope table or a row without its name");
            compare(Array.from(new Set(frames.map(frame => frame.sizes.join(" ")))), [sizes.join(" ")],
                    "The table and the window keep their width and height in every drawn frame");
            compare(counts[2], counts[1], "Ten more changes of the element leave no more items than ten before");
        } finally {
            app.frameSwapped.disconnect(look);
        }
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

    function test_compact_picker_accepts_a_tile_double_click() {
        Ui.inCompactWindow(test, app, () => {
            tryCompare(dialog, "opened", true, 2000, "The Type picker stays open when the window becomes compact");
            const item = tile("Ce");
            const point = Ui.compactClickPoint(test, item);
            mouseDoubleClickSequence(item, point.x, point.y);
            tryCompare(dialog, "visible", false, 2000, "At 800 × 800 a double click closes the Type picker");
            compare(siteType(), "Ce", "The compact picker commits the natural element from the clicked tile");
        });
    }

    function test_compact_picker_accepts_an_isotope_click() {
        Ui.inCompactWindow(test, app, () => {
            tryCompare(dialog, "opened", true, 2000, "The Type picker stays open when the window becomes compact");
            search("Li");
            const lithium = tile("Li");
            const tilePoint = Ui.compactClickPoint(test, lithium);
            mouseClick(lithium, tilePoint.x, tilePoint.y);
            let row;
            tryVerify(() => (row = findChild(dialog.contentItem, "atomType.isotope.6Li")), 2000,
                      "Selecting Lithium reveals its isotope row before scrolling to it");
            const rowPoint = Ui.compactClickPoint(test, row);
            mouseClick(row, rowPoint.x, rowPoint.y);
            tryCompare(dialog, "visible", false, 2000, "At 800 × 800 the isotope click closes the Type picker");
            compare(siteType(), "6Li", "The compact picker commits the clicked lithium isotope");
        });
    }
}
