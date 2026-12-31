import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

Item {
    id: surface
    width: 1200
    height: 900
    TestCase {
        id: test
        name: "BondPairRules"
        when: windowShown
        visible: true
        width: 1200
        height: 900
        property var page
        property var root
        // Ho2BaNiO5 (D1B tutorial): Ni-O 1.8771 Å (apical) and 2.1898 Å (equatorial). The automatic range of Ni-O is
        // [0, 1.24 + 0.66 + 0.25] = [0, 2.15] Å, so by default only the apical Ni-O bond.
        readonly property real apical: 1.877065
        readonly property real equatorial: 2.189822
        readonly property real automaticMax: 2.15
        Component {
            id: pageFactory
            StructurePage {
                current: true
                visible: true
            }
        }
        function cleanup() {
            if (page)
                page.destroy();
            page = null;
            verify(waitForRendering(surface), "The Structure page retires before the project closes");
            Session.closeProject();
        }
        function click(item) {
            verify(item !== null && item.visible && item.enabled, "The bond rule control is a real visible enabled control");
            Ui.scrollIntoView(Ui.target(item));
            verify(waitForPolish(page), "Structure input follows the actual sidebar layout");
            const at = Ui.clickPoint(Ui.target(item));
            verify(at !== null, "The bond rule control has an exposed pointer target");
            mouseClick(Ui.target(item), at.x, at.y);
            verify(waitForPolish(page), "The bond rule input completes its layout");
        }
        function expand(name) {
            let group;
            tryVerify(() => (group = Ui.find(page, "group." + name, true)) !== null, 1500, "The Structure sidebar exposes the " + name + " group");
            if (group.collapsed)
                click(group);
            tryVerify(() => !group.collapsed && !group.folding, 1500, "The " + name + " group is expanded");
            return group;
        }
        function structureText() {
            return SettingsProof.repoText(ExampleRoots.fixed("pd-neut-cwl_ho2banio5-d1b/project/structures/Ho2BaNiO5_14_80.edi")).replace("data_Ho2BaNiO5_14_80", "data_cosio");
        }
        function reopenPage() {
            page = pageFactory.createObject(test, {
                width: 1200,
                height: test.height
            });
            verify(page !== null && waitForPolish(page) && waitForRendering(page), "The production Structure page renders Ho2BaNiO5");
        }
        function open(text) {
            Preferences.resetToDefaults();
            root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/legacy_structure_project/compact-project"));
            verify(SettingsProof.write(root, "structures/cosio.edi", text || structureText()), "The witness supplies the published Ho2BaNiO5 structure");
            verify(SettingsProof.write(root, "experiments/d20.edi", SettingsProof.repoText("tests/fixtures/structure_features/neutron.edi")), "The witness declares a neutron experiment");
            verify(SettingsProof.write(root, "analysis/analysis.edi", "_edi.schema_version 3\n_fitting_mode.type single\n"), "The input has no dangling aliases");
            verify(Session.openProject(root), "The real loader opens Ho2BaNiO5");
            tryCompare(Session.project, "calculating", false, 10000, "The Ho2BaNiO5 calculation completes");
            reopenPage();
        }
        function openBondRules() {
            click(findChild(page, "sideBar.tab.extras"));
            return expand("geom");
        }
        // The table row of the pair, found by its shown elements.
        function pairRow(first, second, group = null, timeLeft = ms => ms) {
            group = group ?? openBondRules();
            const shownRows = () => Render.descendants(group).filter(item => item.visible && /^geom\.bondRules\.element1\.\d+$/.test(item.objectName));
            // The rows are made as the group unfolds.
            tryVerify(() => shownRows().length >= 10, timeLeft(3000), "The unfolded Bond settings finish showing their rows");
            const firsts = shownRows();
            compare(firsts.length, 10, "Bond settings list one row per element pair of Ba, Ho, Ni and O, the same element twice included");
            const get = (name, index) => findChild(group, "geom.bondRules." + name + "." + index);
            const cell = firsts.find(item => {
                const other = get("element2", item.objectName.split(".").pop());
                return other !== null && [String(item.text), String(other.text)].sort().join("|") === [first, second].sort().join("|");
            });
            verify(cell !== undefined, "Bond settings show a row for the " + first + "-" + second + " pair");
            const index = cell.objectName.split(".").pop();
            return {
                min: get("minDistance", index),
                max: get("maxDistance", index),
                enabled: get("enabled", index),
                reset: get("reset", index)
            };
        }
        function number(field) {
            verify(field !== null, "The bond rule distance is a real field");
            return Number(String(field.text).replace(/−/g, "-"));
        }
        function type(field, value) {
            let input = field;
            if (typeof input.selectAll !== "function")
                input = Render.descendants(field).find(item => typeof item.selectAll === "function");
            verify(input !== undefined && !input.readOnly, "A bond rule distance is edited through its text input");
            click(input);
            keyClick(Qt.Key_A, Qt.ControlModifier);
            for (const character of String(value))
                keyClick(character);
            keyClick(Qt.Key_Return);
            tryCompare(Session.project, "calculating", false, 10000, "The bond rule edit completes its geometry update");
        }
        function automatic(row, why) {
            verify(Math.abs(number(row.min)) < 1e-4, "The automatic Ni-O minimum is the 0 Å cutoff: " + why);
            verify(Math.abs(number(row.max) - automaticMax) < 1e-4, "The automatic Ni-O maximum is 1.24 + 0.66 + 0.25 Å: " + why);
            verify(row.enabled.on, "An automatic pair bonds: " + why);
            verify(row.min.minored && row.max.minored, "An automatic pair shows its range dimmed, not marked overridden: " + why);
            verify(row.reset !== null && !row.reset.enabled, "An automatic pair has nothing to reset: " + why);
        }
        function overridden(row, why) {
            verify(!row.min.minored && !row.max.minored, "An edited pair is marked overridden, its range no longer dimmed: " + why);
            verify(row.reset !== null && row.reset.enabled, "An edited pair offers its reset to automatic: " + why);
        }
        // The Ni-O distances Info > Bonds lists.
        function nickelOxygen() {
            click(findChild(page, "sideBar.tab.info"));
            const group = expand("geom_bond");
            const list = findChild(group, "geom.bonds");
            verify(list !== null, "Info > Bonds shows its bond list");
            const found = [];
            for (let index = 0; index < list.count; ++index) {
                list.positionViewAtIndex(index, ListView.Contain);
                verify(waitForPolish(list), "The bond list positions its row");
                const get = name => findChild(group, "geom.bonds." + name + "." + index);
                tryVerify(() => get("site1") !== null && get("site2") !== null && get("distance") !== null, 1000, "Each listed bond shows its two sites and distance");
                const sites = [String(get("site1").text), String(get("site2").text)].sort();
                if (sites[0] === "NI" && /^O\d+(_\d+)?$/.test(sites[1]))
                    found.push(Number(String(get("distance").text)));
            }
            return found;
        }
        function hasDistance(distances, value) {
            return distances.some(d => Math.abs(d - value) <= 0.0000500001);
        }
        function test_margin_is_named_bond_length_margin() {
            compare(Session.label("geom.bond_distance_inc").toLowerCase(), "bond length margin", "The global margin is labelled Bond length margin");
            compare(Session.units("geom.bond_distance_inc"), "Å", "The bond length margin is in angstrom");
            open();
            click(findChild(page, "sideBar.tab.extras"));
            const field = findChild(expand("geom"), "geom.bond_distance_inc");
            verify(field !== null && field.visible, "Bond settings show the bond length margin field");
            const tip = String(field.ToolTip.text);
            verify(/covalent/i.test(tip) && /1\.3/.test(tip), "The margin's tooltip gives the bond rule: the covalent radii plus the margin, capped at 1.3 times the nearer neighbour");
        }
        function test_project_without_rows_opens_on_the_automatic_rule() {
            open();
            automatic(pairRow("Ni", "O"), "a project with no pair rows");
            const distances = nickelOxygen();
            verify(hasDistance(distances, apical), "Info > Bonds lists the apical 1.8771 Å Ni-O bond");
            verify(!hasDistance(distances, equatorial), "Info > Bonds lists no 2.1898 Å Ni-O bond under the automatic rule");
            verify(!Session.project.canUndo, "Opening a project leaves nothing to undo");
        }
        function test_wider_row_lists_equatorial_bonds_and_undoes() {
            open();
            type(pairRow("Ni", "O").max, 2.3);
            overridden(pairRow("Ni", "O"), "a wider maximum");
            verify(hasDistance(nickelOxygen(), equatorial), "A Ni-O row up to 2.3 Å lists the 2.1898 Å Ni-O bonds on Info");
            verify(Session.project.canUndo, "A bond rule edit can be undone");
            Session.project.undo();
            tryCompare(Session.project, "calculating", false, 10000, "The undo completes its geometry update");
            automatic(pairRow("Ni", "O"), "after undoing the wider maximum");
            verify(!hasDistance(nickelOxygen(), equatorial), "Undo removes the 2.1898 Å Ni-O bonds again");
        }
        function test_raised_minimum_drops_apical_bonds_and_undoes() {
            open();
            type(pairRow("Ni", "O").min, 1.9);
            overridden(pairRow("Ni", "O"), "a raised minimum");
            verify(!hasDistance(nickelOxygen(), apical), "A Ni-O minimum of 1.9 Å drops the 1.8771 Å bonds");
            Session.project.undo();
            tryCompare(Session.project, "calculating", false, 10000, "The undo completes its geometry update");
            automatic(pairRow("Ni", "O"), "after undoing the raised minimum");
            verify(hasDistance(nickelOxygen(), apical), "Undo restores the 1.8771 Å Ni-O bonds");
        }
        function test_switching_a_pair_off_and_undo() {
            open();
            compare(page.width, 1200, "The Ni–O switch must be reachable at the authored Structure width");
            const group = openBondRules();
            const timeLeft = Ui.readinessDeadline(test, 8000, "the scrolled and drawn Ni–O switch at 1200 px");
            const row = pairRow("Ni", "O", group, timeLeft);
            verify(row.enabled !== null, "The Ni–O row has its own enable switch");
            Ui.scrollIntoView(row.enabled);
            verify(waitForPolish(page, timeLeft(5000)), "The 1200 px Structure sidebar lays out the scrolled Ni–O row");
            const toggle = pairRow("Ni", "O", group, timeLeft).enabled;
            verify(toggle !== null, "The Ni–O switch is still present after scrolling");
            const point = Ui.pointerAfterFrame(test, surface.Window.window, toggle, null, timeLeft);
            mouseClick(toggle, point.x, point.y);
            tryCompare(Session.project, "calculating", false, 10000, "Switching a pair off completes its geometry update");
            verify(!pairRow("Ni", "O").enabled.on, "The switched-off pair shows off");
            overridden(pairRow("Ni", "O"), "a pair switched off");
            compare(nickelOxygen().length, 0, "A switched-off Ni-O pair lists no Ni-O bond on Info");
            Session.project.undo();
            tryCompare(Session.project, "calculating", false, 10000, "The undo completes its geometry update");
            automatic(pairRow("Ni", "O"), "after undoing the switch");
            verify(hasDistance(nickelOxygen(), apical), "Undo restores the Ni-O bonds");
        }
        function test_reset_to_automatic_and_its_undo() {
            open();
            type(pairRow("Ni", "O").max, 2.3);
            click(pairRow("Ni", "O").reset);
            tryCompare(Session.project, "calculating", false, 10000, "The reset completes its geometry update");
            automatic(pairRow("Ni", "O"), "after reset to automatic");
            verify(!hasDistance(nickelOxygen(), equatorial), "Reset removes the 2.1898 Å Ni-O bonds");
            Session.project.undo();
            tryCompare(Session.project, "calculating", false, 10000, "The undo completes its geometry update");
            const row = pairRow("Ni", "O");
            overridden(row, "after undoing the reset");
            verify(Math.abs(number(row.max) - 2.3) < 1e-4, "Undoing the reset brings back the 2.3 Å maximum");
            verify(hasDistance(nickelOxygen(), equatorial), "Undoing the reset lists the 2.1898 Å Ni-O bonds again");
        }
        function test_edited_row_saves_and_reopens() {
            open();
            type(pairRow("Ni", "O").max, 2.3);
            verify(Session.save(), "The project with an edited pair saves");
            const saved = SettingsProof.text(root, "structures/cosio.edi");
            verify(/_geom_bond_rule\.element_1/.test(saved), "The saved structure carries the _geom_bond_rule loop");
            verify(/^Ni\s+O\s+0\.?0*\s+2\.30*\s+true\s*$/m.test(saved), "The saved row is Ni O 0 2.3 true");
            page.destroy();
            page = null;
            verify(waitForRendering(surface), "The page retires before the edited project closes");
            Session.closeProject();
            verify(Session.openProject(root), "The saved project reopens");
            tryCompare(Session.project, "calculating", false, 10000, "The reopened calculation completes");
            reopenPage();
            const row = pairRow("Ni", "O");
            overridden(row, "after reopening");
            verify(Math.abs(number(row.max) - 2.3) < 1e-4, "The reopened row keeps its 2.3 Å maximum");
            verify(hasDistance(nickelOxygen(), equatorial), "The reopened project lists the 2.1898 Å Ni-O bonds");
        }
    }
}
