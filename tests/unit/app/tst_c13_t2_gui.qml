import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "../../fixtures/current_row_style/reference.js" as RowStyle
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "C13T2Gui"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    function initTestCase() {
        failOnWarning(/.*/);
        appWindow = application.createObject(null);
        verify(appWindow !== null, "GUI: production Main loads");
        // Main restores shared window geometry during construction. Size this witness after that restore.
        appWindow.width = 1280;
        appWindow.height = 800;
        tryCompare(appWindow, "width", 1280, 2000, "GUI layout contracts use the declared full-size viewport independently of the supported minimum");
        tryCompare(appWindow, "height", 800, 2000, "GUI layout contracts retain their declared full-size viewport height");
        verify(waitForRendering(appWindow.contentItem), "GUI: production window renders");
    }
    function init() {
        // Offscreen software has no GL context; changing a tensor also refreshes the 3D scene.
        // Keep all other warnings fatal, including every warning in cases without a scene refresh.
        const refreshesScene = ["test_adp_view_uses_probability_in_atom_scale_position", "test_each_declared_adp_type_has_the_required_editor_state", "test_analysis_tensor_rows_stay_with_their_site"].includes(qtest_results.functionName);
        failOnWarning(refreshesScene ? /\A(?!QRhiGles2: Failed to create (?:temporary context|context)\z)[\s\S]*\z/ : /.*/);
        Session.closeProject();
        Session.openProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project"));
        verify(Session.hasProject, "GUI: committed editable project opens");
        verify(waitForRendering(appWindow.contentItem), "GUI: opened project renders before locating its input controls");
    }
    function cleanupTestCase() {
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), "GUI: page teardown settles");
        appWindow.destroy();
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }
    function control(name) {
        return Ui.control(Probe, appWindow, name);
    }
    function discover(root, name) {
        if (!root || !root.visible)
            return null;
        if (root.objectName === name && Ui.inPane(Ui.target(root)))
            return root;
        for (const child of root.children || []) {
            const found = discover(child, name);
            if (found)
                return found;
        }
        return null;
    }
    function reveal(page, tier, group, name) {
        click("appBar.tab." + page);
        click("sideBar.tab." + tier);
        let header = null;
        tryVerify(() => {
            header = discover(Ui.page(appWindow), "group." + group);
            return header !== null;
        }, 2000, "GUI: declared category belongs to the selected pane: " + group);
        Ui.scrollIntoView(Ui.target(header));
        Ui.expandGroup(test, Probe, appWindow, "group." + group);
        let wanted = null;
        tryVerify(() => {
            wanted = Ui.find(Ui.page(appWindow), name, true);
            return wanted !== null;
        }, 2000, "GUI: the expanded category owns its requested control: " + name);
        Ui.scrollIntoView(Ui.target(wanted));
        let previous = "", stable = 0;
        tryVerify(() => {
            const exposed = control(name);
            if (!exposed || Ui.moving(appWindow.contentItem)) return false;
            const point = exposed.mapToItem(appWindow.contentItem, 0, 0);
            const geometry = JSON.stringify([point.x, point.y, exposed.width, exposed.height]);
            stable = geometry === previous ? stable + 1 : 0;
            previous = geometry;
            return stable >= 2;
        }, 3000, "GUI: the requested control finishes sidebar and group animations before layout observation: " + name);
        return control(name);
    }
    function search(combo, text) {
        Ui.scrollIntoView(combo);
        const point = Ui.clickPoint(combo);
        verify(point !== null, "GUI: combo is exposed for real input");
        mouseClick(combo, point.x, point.y);
        tryCompare(combo.popup, "opened", true, 2000, "GUI: real click opens the popup");
        const field = Ui.find(combo.popup.contentItem.headerItem, "comboBox.search");
        verify(field !== null, "GUI: filter field is visible at the top of the popup");
        filterText(field, text);
        return field;
    }
    function filterText(field, text) {
        field.forceActiveFocus();
        keyClick(Qt.Key_A, Qt.ControlModifier);
        for (const character of text) {
            keyClick(character === " " ? Qt.Key_Space : character.toUpperCase().charCodeAt(0));
        }
    }
    function expectRed(field) {
        tryVerify(() => field.color.r > field.color.g + 0.15 && field.color.r > field.color.b + 0.15, 1000, "owner 2026-10-06: rejected text actually renders red after the colour transition");
    }
    function textInput(field, keys) {
        field.forceActiveFocus();
        tryCompare(field, "activeFocus", true, 2000, "GUI: numeric input owns keyboard focus before typing");
        keyClick(Qt.Key_A, Qt.ControlModifier);
        for (const key of keys)
            keyClick(key);
        keyClick(Qt.Key_Return);
    }
    function headers(table) {
        const row = Array.from(table.headerItem.children).find(item => item.children.length === table.columnWidths.length);
        verify(row !== undefined, "The ListView header exposes one label per column");
        return Array.from(row.children).map(item => item.text);
    }
    function test_separate_adp_table_and_isotropic_controls() {
        const atoms = reveal("structure", "basic", "atom_site", "atomSites.list");
        compare(JSON.stringify(headers(atoms)), JSON.stringify(["", "ID", "Type", "Fractional x", "Fractional y", "Fractional z", "WP", "Occupancy", ""]), "Atom sites has title-cased headers, an unlabelled index, WP, and no ADP columns");
        const picker = control("atomSite.typeSymbol.0");
        const icon = control("atomSite.icon.0");
        const arrow = control("atomSite.typeArrow.0");
        verify(picker && icon && arrow && arrow.visible, "The Type cell shows the atom's icon and a selector's arrow");
        const middle = item => item.mapToItem(picker, item.width / 2, item.height / 2);
        tryVerify(() => middle(icon).x < middle(arrow).x && picker.contains(middle(icon)) && picker.contains(middle(arrow)),
                  2000, "The atom's icon and the arrow after it lie in the one click target of the Type cell");
        const typeDialog = Ui.openAtomType(test, appWindow, picker);
        typeDialog.close();
        tryCompare(typeDialog, "visible", false, 2000, "The Type dialog releases input before examining ADP");
        const atomLabel = control("atomSite.label.0");
        verify(atomLabel !== null && atomLabel.enabled && !atomLabel.readOnly, "The site ID is editable in Atom sites");
        const table = reveal("structure", "basic", "atom_site_aniso", "atomSiteAdps.list");
        compare(JSON.stringify(headers(table)), JSON.stringify(["", "ID", "Type", "Iso/eq", "11", "22", "33", "12", "13", "23"]), "Atomic displacement has a Type column, Iso/eq, and six component-index headers");
        const sites = Probe.rows(Session.project.currentStructure.atomSites);
        const adps = Probe.rows(Session.project.currentStructure.atomSiteAdps);
        compare(JSON.stringify(adps.map(row => row.label)), JSON.stringify(sites.map(row => row.label)), "owner 2026-10-06: ADP labels copy Atom sites in exactly the same order");
        const adpLabel = control("atomSiteAdp.label.0");
        verify(adpLabel !== null && adpLabel.readOnly, "Atomic displacement displays the matching ID as read-only");
        const iso = control("atomSiteAdp.iso.0");
        verify(iso !== null && iso.enabled && !iso.readOnly, "owner 2026-10-06: Biso scalar is editable");
        for (const component of ["11", "22", "33", "12", "13", "23"]) {
            const field = control("atomSiteAdp.ani" + component + ".0");
            verify(field && field.readOnly && field.text === "", "Isotropic sites leave all tensor fields empty and read-only");
        }
    }
    function test_each_declared_adp_type_has_the_required_editor_state() {
        const picker = reveal("structure", "basic", "atom_site_aniso", "atomSiteAdp.type.0");
        compare(JSON.stringify(Array.from(picker.model)), JSON.stringify(["Biso", "Uiso", "Bani", "Uani", "beta"]), "ADP: all five declared ADP types are selectable");
        for (const type of ["Uiso", "Bani", "Uani", "beta", "Biso"]) {
            Ui.scrollIntoView(picker);
            click("atomSiteAdp.type.0");
            tryCompare(picker.popup, "opened", true, 2000, "ADP: ADP list opens through input");
            const index = Array.from(picker.model).indexOf(type);
            keyClick(Qt.Key_Home);
            for (let i = 0; i < index; ++i)
                keyClick(Qt.Key_Down);
            keyClick(Qt.Key_Return);
            tryCompare(picker.popup, "visible", false, 2000, "ADP: selection finishes closing the ADP popup");
            tryVerify(() => Probe.rows(Session.project.currentStructure.atomSiteAdps)[0].adpType === type, 2000, "ADP: real ADP selection reaches the row model: " + type);
            const anisotropic = ["Bani", "Uani", "beta"].includes(type);
            // Before: non-Biso selected a retired preview object. After: the same
            // iso cell edits both scalar types and displays the tensor equivalent.
            tryVerify(() => {
                const iso = control("atomSiteAdp.iso.0");
                return iso && iso.enabled && iso.readOnly === anisotropic;
            }, 2000, "owner 2026-10-06: equivalent iso is read-only only for anisotropic types");
            // La at the Pm-3m origin: cubic rotations equate all diagonals and
            // mirrors fix off-diagonals to zero; only ani11 is independent.
            for (const component of ["11", "22", "33", "12", "13", "23"])
                tryVerify(() => {
                    const field = control("atomSiteAdp.ani" + component + ".0");
                    if (!field)
                        return false;
                    return anisotropic ? field.enabled && field.readOnly === (component !== "11")
                        : field.readOnly && field.text === "";
                }, 2000, "cubic site symmetry: only the independent tensor component is editable");
        }
    }
    function test_analysis_tensor_rows_stay_with_their_site() {
        const labels = Probe.rows(Session.project.currentStructure.atomSites).map(row => row.label);
        // First and middle sites both have later neighbours; appending all tensors
        // after the scalar rows must fail even when tensor storage itself is sorted.
        for (const siteIndex of [0, 1]) {
            const picker = reveal("structure", "basic", "atom_site_aniso", "atomSiteAdp.type." + siteIndex);
            Ui.scrollIntoView(picker);
            click("atomSiteAdp.type." + siteIndex);
            tryCompare(picker.popup, "opened", true, 2000, "Analysis: the real ADP selector opens");
            keyClick(Qt.Key_Home);
            for (let i = 0; i < Array.from(picker.model).indexOf("Uani"); ++i)
                keyClick(Qt.Key_Down);
            keyClick(Qt.Key_Return);
            tryCompare(picker.popup, "visible", false, 2000, "Analysis: the ADP selection closes");
            tryVerify(() => Probe.rows(Session.project.currentStructure.atomSiteAdps)[siteIndex].adpType === "Uani", 2000, "Analysis: the selected site changes to Uani");
            click("appBar.tab.analysis");
            click("sideBar.tab.basic");
            let table = null;
            tryVerify(() => {
                table = discover(Ui.page(appWindow), "parameters.list");
                return table !== null;
            }, 2000, "Analysis: inspect the parameter table displayed in the selected pane");
            const rows = Probe.rows(table.model).filter(row => row.category === "atom_site" || row.category === "atom_site_aniso");
            verify(rows.some(row => row.category === "atom_site_aniso" && row.rowLabel === labels[siteIndex]), "Analysis: the selected site's independent tensor parameters are actually listed");
            const groups = rows.map(row => row.rowLabel).filter((label, index, values) => index === 0 || label !== values[index - 1]);
            compare(JSON.stringify(groups), JSON.stringify(labels), "owner 2026-10-07: Analysis keeps tensor rows contiguous with their own site in atom order");
            const ownRows = rows.filter(row => row.rowLabel === labels[siteIndex]);
            verify(ownRows[ownRows.length - 1].category === "atom_site_aniso", "Analysis: a site's tensor components follow its visible scalar fields");
            compare(new Set(rows.map(row => row.path)).size, rows.length, "Analysis: regrouping retains unique canonical parameter paths");
            const field = control("parameters.nameFilter");
            verify(field !== null, "Analysis: the displayed table exposes its real name filter");
            filterText(field, labels[siteIndex]);
            compare(field.text.toLowerCase(), labels[siteIndex].toLowerCase(), "Analysis: the name editor receives the site's ID");
            tryCompare(table.sourceModel, "nameFilter", field.text, 2000, "Analysis: the debounced name filter applies the typed site ID");
            const filtered = Probe.rows(table.model).filter(row => row.category === "atom_site" || row.category === "atom_site_aniso");
            compare(JSON.stringify(filtered.map(row => row.path)), JSON.stringify(ownRows.map(row => row.path)), "Analysis: filtering a site retains the same ordered scalar and tensor parameter identities");
            field.forceActiveFocus();
            keyClick(Qt.Key_A, Qt.ControlModifier);
            keyClick(Qt.Key_Backspace);
            tryCompare(table.sourceModel, "nameFilter", "", 2000, "Analysis: clearing the name editor resets the applied filter before changing sites");
        }
    }
    function test_atom_filter_recovers_from_red_and_commits_element() {
        const picker = reveal("structure", "basic", "atom_site", "atomSite.typeSymbol.0");
        const dialog = Ui.openAtomType(test, appWindow, picker);
        const field = findChild(dialog.contentItem, "atomType.search");
        verify(field && field.visible, "The Type dialog exposes the periodic-table search field");
        filterText(field, "zzzz");
        const cerium = findChild(dialog.contentItem, "atomType.tile.Ce");
        verify(cerium && cerium.opacity < 1, "An unmatched Type query visibly dims the cerium tile");
        const before = Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol;
        keyClick(Qt.Key_Return);
        compare(Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol, before, "owner 2026-10-06: invalid filter never commits an atom type");
        field.forceActiveFocus();
        keyClick(Qt.Key_A, Qt.ControlModifier);
        keyClick(Qt.Key_C);
        keyClick(Qt.Key_E);
        tryCompare(cerium, "opacity", 1, 2000, "An exact element symbol exposes its periodic-table tile");
        keyClick(Qt.Key_Return);
        tryVerify(() => Probe.rows(Session.project.currentStructure.atomSites)[0].typeSymbol === "Ce", 2000, "owner 2026-10-06: Enter chooses the exact valid element through the filter");
    }
    function test_space_group_name_and_number_choose_new_default() {
        const name = reveal("structure", "basic", "space_group", "spaceGroup.nameHM");
        const group = Session.project.currentStructure.spaceGroup;
        group.nameHM = "F d -3 m";
        group.coordSystemCode = "1";
        const field = search(name, "nosuchgroup");
        verify(field.warned && !name.anyMatch, "owner 2026-10-06: unmatched space-group names warn");
        expectRed(field);
        keyClick(Qt.Key_Return);
        compare(group.itNumber, 227, "owner 2026-10-06: invalid name leaves group identity intact");
        filterText(field, "p n m a");
        verify(!field.warned, "owner 2026-10-06: filtering ignores case and spaces");
        keyClick(Qt.Key_Return);
        // Closing the popup restores focus before the number field takes it.
        tryCompare(name.popup, "visible", false, 2000, "GUI: name selection finishes closing before number input");
        tryCompare(group, "itNumber", 62, 2000, "owner 2026-10-06: name edit resolves IT number");
        tryCompare(group, "coordSystemCode", "abc", 2000, "International Tables: Pnma has the abc default setting");
        const number = control("spaceGroup.itNumber");
        textInput(number, [Qt.Key_2, Qt.Key_2, Qt.Key_5]);
        tryCompare(group, "itNumber", 225, 2000, "owner 2026-10-06: number input commits the exact requested IT number");
        tryCompare(group, "nameHM", "F m -3 m", 2000, "owner 2026-10-06: number edit resolves the group name");
        tryCompare(group, "coordSystemCode", "1", 2000, "owner example: Fm-3m resolves its default code 1");
        group.nameHM = "F d -3 m";
        group.coordSystemCode = "2";
        const code = control("spaceGroup.coordSystemCode");
        const codeField = search(code, "nosuchcode");
        verify(codeField.warned && !code.anyMatch, "owner 2026-10-06: unmatched setting codes warn");
        expectRed(codeField);
        keyClick(Qt.Key_Return);
        compare(group.coordSystemCode, "2", "owner 2026-10-06: invalid code leaves setting intact");
        filterText(codeField, "1");
        verify(!codeField.warned, "owner 2026-10-06: setting code is filterable");
        keyClick(Qt.Key_Return);
        tryCompare(code.popup, "visible", false, 2000, "GUI: setting selection finishes closing before checking its identity");
        tryCompare(group, "coordSystemCode", "1", 2000, "owner 2026-10-06: selected setting remains editable");
        compare(group.itNumber, 227, "owner 2026-10-06: setting edit retains group identity");
    }
    function test_invalid_number_is_red_and_unapplied() {
        const field = reveal("structure", "basic", "space_group", "spaceGroup.itNumber");
        const before = Session.project.currentStructure.spaceGroup.itNumber;
        for (const keys of [[Qt.Key_0], [Qt.Key_2, Qt.Key_3, Qt.Key_1], [Qt.Key_6, Qt.Key_2, Qt.Key_Period, Qt.Key_5]]) {
            textInput(field, keys);
            verify(field.warned, "owner 2026-10-06: only whole IT numbers in 1..230 are admitted");
            expectRed(field);
            compare(Session.project.currentStructure.spaceGroup.itNumber, before, "owner 2026-10-06: invalid IT number leaves space-group identity intact");
        }
        textInput(field, [Qt.Key_6, Qt.Key_2]);
        verify(!field.warned, "owner 2026-10-06: valid IT number clears red");
        compare(Session.project.currentStructure.spaceGroup.itNumber, 62, "owner 2026-10-06: valid IT number commits");
    }
    function nativeAtomGlyph(root) {
        if (!root || !root.visible)
            return null;
        if (root.isIcon && root.modelData.icon === "ed:atom-sites" && Probe.nativeText(root) && Ui.rendered(root))
            return root;
        for (const child of root.children || []) {
            const found = nativeAtomGlyph(child);
            if (found)
                return found;
        }
        return null;
    }
    function test_atom_icon_colours_follow_structure_palette_in_both_tables() {
        const colours = [
            {
                scheme: "jmol",
                value: "#70d4ff"
            },
            {
                scheme: "vesta",
                value: "#5ac449"
            }
        ];
        for (const palette of colours) {
            Session.project.structureViewOptions.colorScheme = palette.scheme;
            const picker = reveal("structure", "basic", "atom_site", "atomSite.typeSymbol.0");
            const glyph = nativeAtomGlyph(control("atomSite.icon.0"));
            verify(glyph !== null, "owner 2026-10-06: Atom sites draws its coloured atom glyph beside the type");
            click("appBar.tab.analysis");
            click("sideBar.tab.basic");
            let table = null;
            tryVerify(() => {
                table = discover(Ui.page(appWindow), "parameters.list");
                return table !== null;
            }, 2000, "owner 2026-10-06: Analysis parameter table belongs to the selected pane");
            const rows = Probe.rows(table.sourceModel);
            const index = rows.findIndex(row => row.parameter && row.parameter.rowLabel === "La" && row.parameter.name === "occupancy");
            verify(index >= 0, "owner 2026-10-06: Analysis shows the same La occupancy row after its show-filters");
            table.positionViewAtIndex(index, ListView.Center);
            tryVerify(() => control("parameters.name." + index) !== null, 2000, "owner 2026-10-06: the selected Analysis name is exposed");
            const line = control("parameters.name." + index);
            const atom = nativeAtomGlyph(line);
            verify(atom !== null, "owner 2026-10-06: Analysis draws its atom glyph");
            // A text fades to a new colour: read it where the fade has ended.
            let shown = "", kept = 0;
            tryVerify(() => {
                const now = String(atom.color) + " " + String(glyph.color);
                kept = now === shown ? kept + 1 : 0;
                shown = now;
                return kept >= 5;
            }, 5000, "The atom icons come to rest at the colour of the " + palette.scheme + " scheme");
            compare(String(atom.color), String(glyph.color), "The same element uses one readable colour in both table consumers");
            const theme = Style.Colors.isDarkPalette ? "dark" : "light";
            console.log("LEGACY_ELEMENT " + JSON.stringify({
                scheme: palette.scheme,
                symbol: "La",
                consumers: [
                    {
                        colour: String(glyph.color),
                        backgrounds: [String(Style.Colors.mainContentBackground), RowStyle.reference.odd[theme], RowStyle.reference.even[theme], RowStyle.reference.hover[theme]]
                    },
                    {
                        colour: String(atom.color),
                        backgrounds: [String(Style.Colors.mainContentBackground), RowStyle.reference.odd[theme], RowStyle.reference.even[theme], RowStyle.reference.hover[theme]]
                    }
                ]
            }));
        }
    }
    function test_adp_view_uses_probability_in_atom_scale_position() {
        const scale = reveal("structure", "settings", "appearance", "structure.appearance.atomScale");
        const appearance = discover(Ui.page(appWindow), "group.appearance");
        verify(appearance !== null && !appearance.collapsed, "The replacement-slot geometry belongs to the actual unfolded Appearance group");
        const location = scale.mapToItem(appearance, 0, 0);
        Session.project.structureViewOptions.atomView = "adp";
        tryVerify(() => control("structure.appearance.adpProbability") !== null, 2000, "owner 2026-10-06: ADP atom view exposes ellipsoid probability");
        const probability = control("structure.appearance.adpProbability");
        compare(Number(probability.text), 0.99, "diffraction-lib v0.21.1: ellipsoid probability defaults to 0.99");
        verify(control("structure.appearance.atomScale") === null, "owner 2026-10-06: ADP view replaces the ball atom scale field");
        verify(waitForPolish(appWindow, 2000), "owner 2026-10-06: replacement field finishes layout");
        tryVerify(() => probability.mapToItem(appearance, 0, 0).x === location.x, 2000, "owner 2026-10-06: probability occupies the atom scale column");
        tryVerify(() => probability.mapToItem(appearance, 0, 0).y === location.y, 2000, "owner 2026-10-06: probability occupies the atom scale row");
    }
    function test_minimizer_is_two_rows_of_two() {
        const type = reveal("analysis", "extras", "minimizer", "minimizer.type");
        const descent = control("minimizer.descent");
        const stopRule = control("minimizer.stopRule");
        const chiSquare = control("minimizer.chiSquareTolerance");
        const shift = control("minimizer.shiftTolerance");
        const iterations = control("minimizer.maxIterations");
        const fields = [type, descent, stopRule, chiSquare, shift, iterations];
        verify(fields.every(item => item !== null), "The full-size minimizer shows both default stop tolerances and the iteration limit");
        const [enginePos, descentPos, rulePos, chiPos, shiftPos, iterationsPos] = fields.map(item => item.mapToItem(appWindow.contentItem, 0, 0));
        compare(enginePos.y, descentPos.y, "The minimizer and descent share the first row");
        compare(rulePos.y, chiPos.y, "The stop rule and chi-square tolerance share the second row");
        compare(shiftPos.y, iterationsPos.y, "The shift tolerance and iteration bound share the third row");
        verify(enginePos.y < rulePos.y && rulePos.y < shiftPos.y && enginePos.x < descentPos.x, "The three row pairs are ordered top to bottom and left to right");
        verify(rulePos.x === enginePos.x && shiftPos.x === enginePos.x && chiPos.x === descentPos.x && iterationsPos.x === descentPos.x, "All minimizer rows align to the same two columns");
        verify(descent.width >= type.width && descent.width >= iterations.width, "owner 2026-10-06: descent names have a full half-row");
    }
}
