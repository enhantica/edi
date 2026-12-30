import QtQuick
import QtQuick.Controls
import QtTest
import "UiInteraction.js" as Ui
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "TooltipSettings.js" as Tooltips
import "RenderedTable.js" as Render
import "../../fixtures/adp_site_symmetry/oracle.js" as Oracle

Item {
    id: surface
    width: 1200
    height: 700
    focus: true
    Component { id: groupComponent; AtomSiteAdpGroup { width: 1180 } }
    Component {
        id: narrowValueField
        ParameterField { x: 16; y: 16; width: 220 }
    }
    Component { id: widthOverride; Binding { restoreMode: Binding.RestoreBindingOrValue } }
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
        function tensorText(cell) {
            const raw = String(cell.text).replace(/[\uE000-\uF8FF]/g, "").replace(/−/g, "-");
            const numeric = Ui.numericText(raw);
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
            const shownIso = Ui.numericText(String(control("atomSiteAdp.iso." + index).text).replace(/[\uE000-\uF8FF]/g, ""));
            if (kind === "beta")
                compare(String(control("atomSiteAdp.iso." + index).text), "", "A beta row leaves its equivalent cell empty");
            else verify(Number.isFinite(shownIso) && Math.abs(shownIso-iso) <= Math.max(2e-12,Math.abs(iso)*0.01), "The rendered equivalent follows the full physical tensor");
            for (let i = 0; i < 6; ++i) {
                const suffix = ["11", "22", "33", "12", "13", "23"][i];
                const item = row["ani" + suffix];

                const cell = control("atomSiteAdp.ani" + suffix + "." + index);
                verify(cell !== undefined, "Every real tensor field is rendered");
                const shown = kind === "beta" ? tensorText(cell) : Ui.numericText(String(cell.text).replace(/[\uE000-\uF8FF]/g, ""));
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
                if (name === "general" && kind === "beta" && label === "La") {
                    checkGeneralBetaWidening(atom, expected[5]);
                    checkDisplacementScroll(table, atom);
                }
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
                    const tooltip = `Equivalent isotropic displacement ${kind[0]} eq, derived from the anisotropic parameters, Å²`;
                    compare(String(isoCell.ToolTip.text), tooltip, "The equivalent tooltip gives the full displacement name and square-angstrom unit");
                    compare(isoCell.item.uid, "atom_site.adp_iso", "The equivalent cell represents the persisted EDI item");
                }
                for (let i = 0; i < 6; ++i) {
                    const suffix = ["11", "22", "33", "12", "13", "23"][i];
                    const cell = control("atomSiteAdp.ani" + suffix + "." + index);
                    verify(cell !== undefined, "The full component tooltip is rendered");
                    const tooltip = String(cell.ToolTip.text);
                    if (kind === "beta") {
                        verify(tooltip.includes("β"), "The full component tooltip follows the row type");
                        verify(tooltip.includes("dimensionless"), "The component tooltip gives its exact unit");
                        if (actual[i] !== 0) {
                            const shown = tensorText(cell);
                            verify(Math.abs(shown - actual[i]) <= Math.abs(actual[i])*0.01, "Rendered beta follows the live physical tensor");
                        }
                    } else {
                        const subscript = [...suffix].map(digit => "₀₁₂₃"[Number(digit)]).join("");
                        compare(tooltip, `Anisotropic displacement parameter ${kind[0]}${subscript}, Å²`,
                                "The component tooltip gives the exact displacement type, tensor index and square-angstrom unit");
                    }
                }
            }
            const table = control("atomSiteAdps.list");
            const headers = Render.texts(table.headerItem).map(item => String(item.text));
            verify(headers.includes("Iso/eq"), "The full-width equivalent header is Iso/eq");
            for (const suffix of ["11", "22", "33", "12", "13", "23"])
                verify(headers.includes(suffix), "Tensor headers are component indices independent of row type");
        }
        function checkDisplacementScroll(table, atom) {
            const wide = table.width;
            const label = control("atomSiteAdp.label." + atom);
            const last = control("atomSiteAdp.ani23." + atom);
            const columns = table.columnWidths;
            const scrollFloorWitness = columns.slice(0, 3).reduce((sum, width) => sum + width, 0)
                + 2 * columns[3];
            table.width = scrollFloorWitness;
            tryVerify(() => table.contentWidth > table.width && table.scrollsSideways, 2000,
                      "Seven numeric displacement columns cannot fit and the real table scrolls horizontally");
            const labelX = label.mapToItem(table, 0, 0).x;
            const lastX = last.mapToItem(table, 0, 0).x;
            table.contentX += table.contentWidth - table.width;
            tryVerify(() => last.mapToItem(table, 0, 0).x < lastX - 1, 2000,
                      "Scrolling reveals the far displacement component");
            fuzzyCompare(label.mapToItem(table, 0, 0).x, labelX, 1, "The atom's ID stays pinned as values scroll");
            table.contentX = table.originX;
            table.width = wide;
            tryVerify(() => !table.scrollsSideways, 2000, "The full-width displacement table fits again");
        }
        function checkGeneralBetaWidening(atom, value) {
            const name = "atomSiteAdp.ani23." + atom;
            const cell = control(name);
            const expected = "0.000440";
            const naturalWidth = cell.width;
            const fontSize = cell.font.pixelSize;
            const two = "4.4×10⁻¹²", one = "4×10⁻¹²";
            const padding = cell.leftPadding + cell.rightPadding;
            const twoWidth = cell.fullMetrics.advanceWidth(two);
            const oneWidth = cell.fullMetrics.advanceWidth(one);
            const narrowWidth = padding + (oneWidth + twoWidth) / 2;
            const binding = createTemporaryObject(widthOverride, cell, {target: cell, property: "width", value: padding + twoWidth + 0.5});
            verify(binding !== null && oneWidth < twoWidth, "The beta field has distinguishable one- and two-digit widths");
            cell.item.value = 4.4e-12;
            tryCompare(cell, "text", two, 2000, "The beta field keeps both significant digits when both fit");
            binding.value = narrowWidth;
            tryCompare(cell, "width", narrowWidth, 2000, "The real beta field enters the one-digit width");
            tryCompare(cell, "text", one, 2000, "The narrower beta field keeps the first digit and the complete power of ten");
            compare(cell.font.pixelSize, fontSize, "A narrower parameter cell preserves the standard font size");
            verify(cell.fontSizeMode === undefined || cell.fontSizeMode === Text.FixedSize,
                   "The parameter cell must not scale its font to fit its number");
            cell.item.value = value;
            // Owning column widths are chosen by type. The restored default width is
            // not a precondition for the entire three-significant-digit token fitting.
            binding.value = Math.max(naturalWidth, Math.ceil(cell.fullMetrics.advanceWidth(expected) +
                cell.leftPadding + cell.rightPadding) + 2);
            tryVerify(() => cell.width > narrowWidth &&
                          cell.width - cell.leftPadding - cell.rightPadding >= cell.fullMetrics.advanceWidth(expected),
                      2000, "The wider beta column has room for all three significant digits");
            tryCompare(cell, "text", expected, 2000, "The wider field restores the complete three-digit token");
            compare(cell.font.pixelSize, fontSize, "The complete token uses the same fixed font size");
            close(cell.item.value, value, "Narrowing and widening preserve the independently authored beta value");
            binding.when = false;
            tryCompare(cell, "width", naturalWidth, 2000, "The beta column returns to its normal layout");
            if (cell.width - cell.leftPadding - cell.rightPadding >= cell.fullMetrics.advanceWidth(expected))
                tryCompare(cell, "text", expected, 2000, "The default column also keeps all three digits when they fit");
        }
        function checkReadOnlyPopup(cell, kind, explanation) {
            const popup = Ui.parameterPopup(this, cell);
            const editor = Ui.parameterValue(this, cell, popup);
            verify(editor.readOnly, "The " + kind + " popup shows a read-only Value field");
            Ui.focusParameter(this, editor);
            Ui.checkPopupValueMark(this, cell, popup, editor, kind);
            const point = Ui.clickPoint(editor);
            verify(point, "The read-only popup Value field exposes its own hover target");
            mouseMove(editor, point.x, point.y);
            tryVerify(() => SettingsProof.tooltipObjects(editor).some(tip => tip.visible && explanation.test(tip.text)),
                      3000, "Hovering the popup Value explains the " + kind + " mark");
            keyClick(Qt.Key_A, Qt.ControlModifier);
            const number = editor.text;
            verify(number !== "" && !/[\uE000-\uF8FF]/.test(number), "The displayed number contains no mark character");
            compare(editor.selectedText, number, "Selecting all in the read-only popup selects only the number");
            keyClick(Qt.Key_C, Qt.ControlModifier);
            tryVerify(() => OnboardingProbe.clipboard() === number, 1000,
                      "Copying the read-only Value places only its number on the clipboard");
            keyClick(Qt.Key_9);
            compare(editor.text, number, "Typing leaves the read-only value alone");
            Ui.checkPopupValueMark(this, cell, popup, editor, kind);
            const path = Ui.parameterPopupItem(this, cell, popup, "path");
            const docs = Ui.parameterPopupItem(this, cell, popup, "docs");
            verify(path && path.visible && path.text.includes("atom_site")
                   && docs && docs.visible && docs.enabled,
                   "A read-only displacement popup exposes its full parameter name and docs link");
            popup.close();
            tryCompare(popup, "visible", false, 2000, "The tensor popup closes before moving to its neighbor");
        }

        function test_read_only_tensor_marks_explain_their_different_origins() {
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/adp_site_symmetry/gui/cubic")),
                   "The independent cubic structure has a symmetry-tied tensor");
            group = groupComponent.createObject(surface, {structure: Session.project.currentStructure});
            verify(group, "The real displacement table renders the cubic tensor");
            group.adps.setType(0, "Uani");
            tryVerify(() => Probe.rows(group.adps)[0].adpType === "Uani", 2000,
                      "The independent cubic tensor is shown in its anisotropic convention");
            Probe.rows(group.adps)[0].ani11.value = 0.0123456789012345;
            const previousTheme = Style.Colors.theme;
            const host = surface.Window.window;
            const previousWidth = host.width;
            const previousAppWidth = AppSizes.appWidth;
            const previousTooltip = Tooltips.level(Preferences);
            Tooltips.setLevel(Preferences, "All");
            try {
                for (const theme of [Style.Colors.LightTheme, Style.Colors.DarkTheme]) {
                    Style.Colors.theme = theme;
                    verify(waitForRendering(group), "The tensor fields are drawn in the selected palette");
                    for (const [field, kind, explanation] of [
                        ["iso", "computed", /Computed from other values/],
                        ["ani22", "symmetry", /Fixed or tied by symmetry/]
                    ]) {
                        const cell = control("atomSiteAdp." + field + ".0");
                        verify(cell && cell.enabled && cell.readOnly,
                               "Each tensor value remains interactive as read-only text: " + field);
                        const point = Ui.clickPoint(cell);
                        verify(point, "The read-only value is exposed for tooltip input");
                        mouseMove(cell, point.x, point.y);
                        tryVerify(() => SettingsProof.tooltipObjects(cell).some(tip => tip.visible && explanation.test(tip.text)),
                                  3000, "The displayed tooltip names the read-only value's origin: " + field);
                        checkReadOnlyPopup(cell, kind, explanation);

                        host.width = 360;
                        AppSizes.appWidth = 360;
                        const narrow = createTemporaryObject(narrowValueField, surface, {
                            item: cell.item, objectName: "narrow.tensor." + field
                        });
                        verify(narrow && waitForPolish(narrow), "The actual parameter field is exposed at 360 px");
                        checkReadOnlyPopup(narrow, kind, explanation);
                        narrow.visible = false;
                        host.width = previousWidth;
                        AppSizes.appWidth = previousAppWidth;
                    }
                }
            } finally {
                host.width = previousWidth;
                AppSizes.appWidth = previousAppWidth;
                Style.Colors.theme = previousTheme;
                Tooltips.setLevel(Preferences, previousTooltip);
            }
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
