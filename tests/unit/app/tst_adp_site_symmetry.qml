import QtQuick
import QtQuick.Controls
import QtTest
import "UiInteraction.js" as Ui
import edi.app
import EdiAcceptance 1.0
import "RenderedTable.js" as Render
import "../../fixtures/adp_site_symmetry/oracle.js" as Oracle

Item {
    id: surface
    width: 1200
    height: 700
    focus: true
    Component { id: groupComponent; AtomSiteAdpGroup { width: 1180 } }
    TextMetrics { id: metrics }
    TestCase {
        name: "AdpSiteSymmetry"
        when: windowShown
        property var group: null
        function init() { failOnWarning(/.*/); }
        function cleanup() {
            if (group !== null) group.destroy();
            group = null;
            Session.closeProject();
        }
        function control(name) {
            return Render.descendants(group).find(item => item.objectName === name);
        }
        function tensorText(cell, value) {
            const glyphs = {"⁻":"-", "⁺":"+", "⁰":"0", "¹":"1", "²":"2", "³":"3", "⁴":"4",
                            "⁵":"5", "⁶":"6", "⁷":"7", "⁸":"8", "⁹":"9"};
            const raw = String(cell.text).replace(/−/g, "-");
            const parts = raw.split("×10");
            if (value !== 0 && Math.abs(value) < 0.001) {
                compare(parts.length, 2, "Scientific beta displays the complete exponent");
                const exponent = [...parts[1]].map(glyph => glyphs[glyph]).join("");
                verify(/^[-+]?[0-9]+$/.test(exponent), "The exponent contains only its sign and digits");
                const [coefficient, targetExponent] = value.toExponential(2).split("e");
                compare(parts[0], coefficient, "Scientific beta keeps three significant digits, including trailing zeros");
                compare(Number(exponent), Number(targetExponent), "Scientific beta renders the signed exponent");
            }
            const numeric = parts.length === 2
                ? Number(parts[0] + "e" + [...parts[1]].map(glyph => glyphs[glyph]).join(""))
                : Number(raw);
            metrics.font = cell.font;
            metrics.text = String(cell.text);
            verify(metrics.advanceWidth <= cell.width - (cell.leftPadding || 0) - (cell.rightPadding || 0) + 0.01,
                   "The exact displayed beta value fits within the cell padding");
            return numeric;
        }
        function values(row) {
            return ["11", "22", "33", "12", "13", "23"].map(suffix => row["ani" + suffix].value);
        }
        function close(actual, expected, message) {
            verify(Math.abs(actual - expected) <= Math.max(2e-12, Math.abs(expected)*2e-10), message);
        }
        function complete(name, kind, values, allowed) {
            const matrix = Oracle.frozen.completion[name][kind][allowed.join(",")];
            verify(matrix !== undefined, "Editable GUI seeds span the independent cctbx site subspace");
            return matrix.map(row => row.reduce((sum, coefficient, i) => sum + coefficient*values[allowed[i]], 0));
        }
        function inspect(name, kind, index, expected) {
            const row = Probe.rows(group.adps)[index];
            const actual = values(row);
            const allowed = [0,1,2,3,4,5].filter(i => row["ani" + ["11", "22", "33", "12", "13", "23"][i]].refinable);
            compare(allowed.length, Oracle.frozen.sites[name].rank, "GUI editability has the independently tabulated tensor rank");
            if (name === "cubic") compare(allowed.join(","), "0", "The owner's m-3m seed is ani11");
            const constrained = complete(name, kind, actual, allowed);
            for (let i = 0; i < 6; ++i) {
                close(actual[i], constrained[i], "The live GUI tensor follows its independent site table");
                if (expected) close(actual[i], expected[i], "Every displayed component follows the edited seed");
            }
            const iso = actual.reduce((sum, value, i) => sum + value*Oracle.frozen.weights[name][kind][i], 0);
            close(row.adpIso.value, iso, "The displayed Beq/Ueq uses every tensor term and the cell metric");
            const shownIso = parseFloat(String(control("atomSiteAdp.iso." + index).text).replace(/−/g, "-"));
            if (kind === "beta")
                compare(String(control("atomSiteAdp.iso." + index).text), "", "A beta row leaves its equivalent cell empty");
            else verify(Number.isFinite(shownIso) && Math.abs(shownIso-iso) <= Math.max(2e-12,Math.abs(iso)*0.01), "The rendered equivalent follows the full physical tensor");
            for (let i = 0; i < 6; ++i) {
                const suffix = ["11", "22", "33", "12", "13", "23"][i];
                const item = row["ani" + suffix];

                const cell = control("atomSiteAdp.ani" + suffix + "." + index);
                verify(cell !== undefined, "Every real tensor field is rendered");
                const shown = kind === "beta" ? tensorText(cell, actual[i]) : parseFloat(String(cell.text).replace(/−/g, "-"));
                verify(Number.isFinite(shown) && Math.abs(shown-actual[i]) <= Math.max(2e-12,Math.abs(actual[i])*0.01), "Actual tensor text follows its live physical value");

            }
            return allowed;
        }
        function checkSite(name, kind) {
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/adp_site_symmetry/gui/" + name)), "The independent same-site GUI vehicle opens");
            group = groupComponent.createObject(surface, {structure: Session.project.currentStructure});
            verify(group !== null, "The production ADP group is instantiated");
            const table = Ui.find(group, "atomSiteAdps.list", true);
            verify(table !== null, "The editable tensor group exposes its actual table");
            table.width = group.width;
            const tracked = {};
            for (const label of ["La", "Ba"]) {
                const atom = Probe.rows(group.adps).findIndex(row => row.label === label);
                verify(atom >= 0, "The GUI preserves each authored atom identity");
                group.adps.setType(atom, kind);
                tryVerify(() => Probe.rows(group.adps)[atom].adpType === kind, 2000, "Each same-site atom converts to its declared tensor type");
                table.positionViewAtIndex(atom, ListView.Contain);
                table.forceLayout();
                verify(waitForPolish(group), "The selected site's rendered tensor row settles before input");
                const expected = Oracle.frozen.sites[name].types[kind].positive.map(value => value*(label === "La" ? 1 : 1.7));
                const allowed = inspect(name, kind, atom, expected);
                if (name === "general" && kind === "beta" && label === "La")
                    checkGeneralBetaWidening(table, atom, expected[5]);
                tracked[label] = expected;
                for (const previous of Object.keys(tracked))
                    inspect(name, kind, Probe.rows(group.adps).findIndex(row => row.label === previous), tracked[previous]);
                for (const i of allowed) {
                    const row = Probe.rows(group.adps)[atom];
                    const edited = values(row);
                    edited[i] = Number((edited[i] + Math.max(Math.abs(edited[i]), 0.0001)*0.17).toFixed(12));
                    const suffix = ["11", "22", "33", "12", "13", "23"][i];
                    let cell;
                    tryVerify(() => {
                        cell = control("atomSiteAdp.ani" + suffix + "." + atom);
                        return Ui.exposed(cell);
                    }, 2000, "The tensor seed has a real pointer target after the previous edit settles: " + suffix);
                    const popup = Ui.parameterPopup(this, cell);
                    const editor = Ui.parameterValue(this, cell, popup);
                    Ui.focusParameter(this, editor);
                    keyClick(Qt.Key_A, Qt.ControlModifier);
                    for (const character of String(edited[i])) keyClick(character.charCodeAt(0));
                    keyClick(Qt.Key_Return);
                    popup.close();
                    wait(0);
                    tracked[label] = complete(name, kind, edited, allowed);
                    for (const previous of Object.keys(tracked))
                        inspect(name, kind, Probe.rows(group.adps).findIndex(row => row.label === previous), tracked[previous]);
                }
                for (let i = 0; i < 6; ++i) if (!allowed.includes(i)) {
                    const before = values(Probe.rows(group.adps)[atom]);
                    surface.forceActiveFocus();
                    mouseClick(control("atomSiteAdp.ani" + ["11", "22", "33", "12", "13", "23"][i] + "." + atom));
                    keyClick(Qt.Key_A, Qt.ControlModifier); keyClick(Qt.Key_9); keyClick(Qt.Key_Return); wait(0);
                    inspect(name, kind, atom, before);
                }
                const before = values(Probe.rows(group.adps)[atom]);
                surface.forceActiveFocus(); mouseClick(control("atomSiteAdp.iso." + atom));
                keyClick(Qt.Key_A, Qt.ControlModifier); keyClick(Qt.Key_9); keyClick(Qt.Key_Return); wait(0);
                inspect(name, kind, atom, before);
            }

        }
        function checkLabels(name, kind) {
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/adp_site_symmetry/gui/" + name)), "The independent label vehicle opens");
            group = groupComponent.createObject(surface, {structure: Session.project.currentStructure});
            verify(group !== null, "The production ADP group renders its labels");
            for (let index = 0; index < 2; ++index) {
                group.adps.setType(index, kind); wait(0);
                const row = Probe.rows(group.adps)[index], actual = values(row);
            const isoCell = control("atomSiteAdp.iso." + index);
            verify(isoCell !== undefined, "The real equivalent cell is rendered");
            if (kind === "beta") {
                compare(String(isoCell.text), "", "A beta label row leaves its equivalent value empty");
            } else {
            verify(String(isoCell.ToolTip.text).includes(kind === "Uani" ? "U eq" : "B eq"), "The equivalent tooltip names its exact quantity");
            verify(String(isoCell.ToolTip.text).includes("Å²"), "The equivalent tooltip gives its square-angstrom unit");
            verify(String(isoCell.ToolTip.text).includes("_atom_site.adp_iso"), "The equivalent tooltip names the persisted EDI item");
            }
                for (let i = 0; i < 6; ++i) {
                    const suffix = ["11", "22", "33", "12", "13", "23"][i];
                    const cell = control("atomSiteAdp.ani" + suffix + "." + index);
                    verify(cell !== undefined, "The full component tooltip is rendered");
                const tooltip = String(cell.ToolTip.text);
                verify(tooltip.includes(kind === "beta" ? "β" : kind[0]), "The full component tooltip follows the row type");
                verify(tooltip.includes(kind === "beta" ? "dimensionless" : "Å²"), "The component tooltip gives its exact unit");
                if (kind === "beta" && actual[i] !== 0) {
                    const shown = tensorText(cell, actual[i]);
                    verify(Math.abs(shown - actual[i]) <= Math.abs(actual[i])*0.01, "Rendered beta follows the live physical tensor");

                }
                }
            }
            const table = control("atomSiteAdps.list");
            const headers = Render.texts(table.headerItem).map(item => String(item.text));
            verify(headers.includes("Iso/eq"), "The full-width equivalent header is Iso/eq");
            for (const suffix of ["11", "22", "33", "12", "13", "23"])
                verify(headers.includes(suffix), "Tensor headers are component indices independent of row type");
        }
        function checkGeneralBetaWidening(table, atom, value) {
            const name = "atomSiteAdp.ani23." + atom;
            const narrow = control(name);
            const expected = "4.40×10⁻⁴";
            compare(String(narrow.text), expected, "The narrow cell retains the full rounded token");
            tensorText(narrow, value);
            const width = narrow.width;
            const initialWidth = group.width;
            group.width += 400;
            table.width = group.width;
            table.forceLayout();
            tryVerify(() => control(name).width > width, 2000, "The widened table gives the actual beta field more space");
            const wide = control(name);
            compare(String(wide.text), expected, "Widening preserves the complete rounded token");
            tensorText(wide, value);
            group.width = initialWidth;
            table.width = initialWidth;
            table.forceLayout();
        }
        function test_cubic_Uani() { checkSite("cubic", "Uani"); }
        function test_cubic_Bani() { checkSite("cubic", "Bani"); }
        function test_cubic_beta() { checkSite("cubic", "beta"); }
        function test_tetragonal_Uani() { checkSite("tetragonal", "Uani"); }
        function test_tetragonal_Bani() { checkSite("tetragonal", "Bani"); }
        function test_tetragonal_beta() { checkSite("tetragonal", "beta"); }
        function test_hexagonal_Uani() { checkSite("hexagonal", "Uani"); }
        function test_hexagonal_Bani() { checkSite("hexagonal", "Bani"); }
        function test_hexagonal_beta() { checkSite("hexagonal", "beta"); }
        function test_general_Uani() { checkSite("general", "Uani"); }
        function test_general_Bani() { checkSite("general", "Bani"); }
        function test_general_beta() { checkSite("general", "beta"); }
        function test_labels_cubic_Uani() { checkLabels("cubic", "Uani"); }
        function test_labels_cubic_Bani() { checkLabels("cubic", "Bani"); }
        function test_labels_cubic_beta() { checkLabels("cubic", "beta"); }
        function test_labels_tetragonal_Uani() { checkLabels("tetragonal", "Uani"); }
        function test_labels_tetragonal_Bani() { checkLabels("tetragonal", "Bani"); }
        function test_labels_tetragonal_beta() { checkLabels("tetragonal", "beta"); }
        function test_labels_hexagonal_Uani() { checkLabels("hexagonal", "Uani"); }
        function test_labels_hexagonal_Bani() { checkLabels("hexagonal", "Bani"); }
        function test_labels_hexagonal_beta() { checkLabels("hexagonal", "beta"); }
        function test_labels_general_Uani() { checkLabels("general", "Uani"); }
        function test_labels_general_Bani() { checkLabels("general", "Bani"); }
        function test_labels_general_beta() { checkLabels("general", "beta"); }
    }
}
