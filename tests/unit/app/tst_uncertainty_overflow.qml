import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import PatternPolishAcceptance 1.0
import TooltipAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "AnalysisNumericOverflow"
    when: windowShown
    property var appWindow
    property var expected
    property var location
    property var table
    property var originalTheme
    property string originalTooltipLevel
    Component {
        id: application
        Main {}
    }
    Component { id: widthOverride; Binding { restoreMode: Binding.RestoreBindingOrValue } }
    TextMetrics {
        id: metrics
    }

    function init() {
        originalTheme = Style.Colors.theme;
        originalTooltipLevel = Preferences.toolTipLevel;
        Session.closeProject();
        expected = JSON.parse(Probe.readFile("tests/fixtures/uncertainty_display/expected.json"));
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Numeric overflow acceptance hosts the actual application window");
        appWindow.width = 1300;
        appWindow.height = 1000;
        verify(waitForRendering(appWindow.contentItem), "The numeric table window renders before interaction");
    }
    function cleanup() {
        table = null;
        Session.closeProject();
        Style.Colors.theme = originalTheme;
        Preferences.toolTipLevel = originalTooltipLevel;
        appWindow.destroy();
        appWindow = null;
        Probe.releaseScratchProjects();
    }
    function showAnalysis() {
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 3000, "Analysis reaches the real viewport before inspecting numeric columns");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        table = Ui.find(Ui.page(appWindow), "parameters.list", true);
        verify(table !== null && table.sourceModel !== null, "The real Analysis table exposes its production parameter filter");
    }
    function open(rule, narrowColumn = "") {
        location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fit_tables/five"));
        if (narrowColumn !== "") {
            const rows = expected.rules[rule];
            const index = narrowColumn === "value" ? 0 : rows.findIndex(row =>
                row.block === "wish_2_9" && row.name === "decay_beta_0");
            verify(index >= 0, "The narrow numeric witness names an independent fixture row");
            const ref = rows[index];
            const file = "experiments/" + ref.block + ".edi";
            const text = SettingsProof.text(location, file);
            const pattern = new RegExp("^_peak\\." + ref.name + "\\s+\\S+", "m");
            verify(pattern.test(text), "The constructed value seam addresses an existing saved asymmetry parameter");
            // The uncertainty's discarded digits distinguish a full-value tooltip from
            // an exact scientific rendering, which the app has no reason to annotate.
            const narrow = narrowColumn === "value" ? expected.narrow_value : {
                token: "0.0053200000(512345)", su: 0.0000512345,
                su_text: rule === "iucr_19" ? "0.00006" : "0.000052",
                su_scientific: rule === "iucr_19" ? "6e-5" : "5.2e-5"
            };
            verify(SettingsProof.write(location, file, text.replace(pattern, "_peak." + ref.name + " " + narrow.token)),
                   "The disposable project receives a precise authored number for the narrow-column comparison");
            rows[index] = Object.assign({}, ref, narrow);
        }
        verify(Session.openProject(location), "The saved NCAF five-bank project opens through the actual application loader");
        Session.project.suRule = rule;
        compare(Session.project.suRule, rule, "The live project selects the independently specified standard-uncertainty rule");
        tryCompare(Session.project, "calculating", false, 15000, "The real NCAF calculation settles before numeric cells are observed");
        showAnalysis();
        const picker = Ui.find(Ui.page(appWindow), "parameters.category", true);
        verify(picker !== null, "The actual category selector exposes Peak asymmetry");
        let index = -1;
        for (let i = 0; i < picker.count; ++i)
            if (picker.model[i].key === "@peakAsymmetry")
                index = i;
        verify(index >= 0, "The category menu contains the real Peak asymmetry option");
        Ui.scrollIntoView(picker);
        const point = Ui.clickPoint(picker);
        verify(point !== null, "The Peak asymmetry selector has an actual pointer target");
        mouseClick(picker, point.x, point.y);
        tryVerify(() => picker.popup.visible, 1000, "The real category selector opens its menu");
        const list = picker.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        verify(waitForPolish(list), "The Peak asymmetry menu entry finishes layout");
        const entry = list.itemAtIndex(index);
        verify(entry !== null, "The actual Peak asymmetry menu delegate is instantiated");
        mouseClick(entry, entry.width / 2, entry.height / 2);
        tryCompare(table, "count", expected.rules[rule].length, 2000, "All four TOF asymmetry rows from every independently inventoried bank are present");
        compare(table.sourceModel.categoryFilter, "@peakAsymmetry", "Pointer selection applies the actual Peak asymmetry filter");
        verify(waitForPolish(table), "The filtered NCAF table finishes layout before numeric checks");
    }
    function reference(parameter, rule) {
        const found = expected.rules[rule].find(row =>
            row.block === parameter.blockName && "instrument_profile." + row.name === parameter.uid);
        verify(found !== undefined, "Every shown TOF asymmetry parameter has an independent saved-decimal reference");
        compare(parameter.value, found.value, "The numeric reference addresses the actual saved parameter value");
        compare(parameter.hasUncertainty && parameter.uncertainty > 0, found.su !== null, "The numeric reference independently distinguishes positive uncertainties from blank uncertainty cells");
        if (found.su !== null)
            fuzzyCompare(parameter.uncertainty, found.su, Math.abs(found.su) * 1e-12, "The observed uncertainty agrees with the independently decoded saved bracket");
        return found;
    }
    function cellAt(index, column) {
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        tryVerify(() => table.itemAtIndex(index) !== null, 2000, "Scrolling materializes the actual requested numeric row");
        const row = table.itemAtIndex(index);
        const cells = Render.cells(row);
        verify(cells.length >= 8, "The actual parameter delegate retains its eight scientific columns");
        const cell = Ui.find(row, "parameters." + column + "." + index, true);
        verify(cell !== null && typeof cell.text === "string", "The requested value or uncertainty column is an actual rendered numeric cell");
        return cell;
    }
    function room(cell) {
        return cell.width - (cell.leftPadding || 0) - (cell.rightPadding || 0);
    }
    function ordinaryWidth(cell, text) {
        metrics.font = cell.font;
        metrics.font.pixelSize = Style.Sizes.fontPixelSize;
        metrics.text = text;
        return metrics.advanceWidth;
    }
    function ownWidth(cell, text, pixels = cell.font.pixelSize) {
        metrics.font = cell.font;
        metrics.font.pixelSize = pixels;
        metrics.text = text;
        return metrics.advanceWidth;
    }
    function chosen(ref, column) {
        if (column === "value" && ref.su === null && ref.value !== 0 &&
            (Math.abs(ref.value) < 0.001 || Math.abs(ref.value) >= 1000))
            return Ui.shorterThreeDigitNumber(ref.value);
        return Ui.shorterRoundedNumber(ref[column + "_text"], ref[column + "_scientific"]);
    }
    function columnPixelSize(column) {
        return column === "value" ? Style.Sizes.fontPixelSize : Style.Sizes.textMinorPixelSize;
    }
    function ncafVisibleText(cell, ref, column) {
        const text = chosen(ref, column);
        const number = column === "value" ? ref.value : Ui.numericText(text);
        metrics.font = cell.font;
        metrics.font.pixelSize = columnPixelSize(column);
        const fits = candidate => {
            metrics.text = candidate;
            return metrics.advanceWidth <= room(cell) + 0.01;
        };
        if (text === "" || number === 0 || fits(text))
            return text;
        if (text.includes("×")) {
            const forms = narrowForms(number, text);
            return forms.find(fits) ?? forms[forms.length - 1];
        }

        const digits = text.replace(/[^0-9]/g, "").replace(/^0+/, "").length;
        if (digits === 0)
            return text;
        const integerDigits = text.split(".")[0].replace(/^[-+]?0*/, "").length;
        const minimum = Math.min(digits, Math.max(2, integerDigits));
        let decimal = text;
        for (let kept = digits - 1; kept >= minimum; --kept) {
            const [mantissa, power] = number.toExponential(kept - 1).split("e");
            decimal = Number(mantissa + "e" + power).toFixed(Math.max(0, kept - 1 - Number(power)));
            if (fits(decimal))
                return decimal;
        }
        const scientific = Ui.scientificText(number.toExponential(1));
        if (fits(scientific))
            return scientific;
        // A cell too narrow for every form clips the shorter of the minimum-precision forms.
        const inkWidth = candidate => {
            metrics.text = candidate;
            return Math.max(metrics.advanceWidth, metrics.tightBoundingRect.width);
        };
        return inkWidth(scientific) < inkWidth(decimal) ? scientific : decimal;
    }
    function widths(kind) {
        const values = table.columns.slice();
        values[3] = kind === "wide" ? 130 : 44;
        values[5] = kind === "wide" ? 100 : 35;
        table.columns = values;
        table.forceLayout();
        verify(waitForPolish(table), "A real live column-width edit finishes the table layout");
    }
    function checkCells(rule, column, requireOverflow) {
        const rows = Probe.rows(table.sourceModel);
        const failures = [];
        let overflow = 0, fitting = 0;
        rows.forEach((row, index) => {
            const ref = reference(row.parameter, rule);
            const cell = cellAt(index, column);
            const full = chosen(ref, column);
            const expectedSize = columnPixelSize(column);
            const exceeds = ownWidth(cell, full, expectedSize) > room(cell) + 0.01;
            if (exceeds)
                overflow++;
            else if (full !== "")
                fitting++;
            const wanted = ncafVisibleText(cell, ref, column);
            if (cell.text !== wanted)
                failures.push(ref.block + "/" + ref.name + ": " + cell.text + " expected " + wanted);
            if (cell.font.pixelSize !== expectedSize)
                failures.push(ref.block + "/" + ref.name + ": the number left its column's font size");
            if (cell.truncated === true || /…|\.\./.test(cell.text))
                failures.push(ref.block + "/" + ref.name + ": the number lost characters to an ellipsis");
            if (ownWidth(cell, wanted, expectedSize) <= room(cell) + 0.01 && cell.contentWidth > room(cell) + 0.5)
                failures.push(ref.block + "/" + ref.name + ": numeric glyphs exceed their column although the expected form fits");
        });
        if (requireOverflow)
            verify(overflow > 0, "The narrow-column control reaches actual ordinary-text overflow rather than an identity layout");
        compare(failures.length, 0, "Every numeric cell shows the independently rounded form for its width at its column's font size: " + failures.join("; "));
        return {
            overflow: overflow,
            fitting: fitting
        };
    }
    function test_cells_data() {
        const cases = [];
        for (const rule of ["iucr_19", "iucr_99"])
            for (const column of ["value", "su"])
                for (const layout of ["default", "wide", "narrow", "resize"])
                    cases.push({
                        tag: [rule, column, layout].join("-"),
                        rule,
                        column,
                        layout
                    });
        return cases;
    }
    function test_cells(data) {
        open(data.rule, data.column === "value" && (data.layout === "narrow" || data.layout === "resize") ? "value" : "");
        if (data.layout === "wide" || data.layout === "resize")
            widths("wide");
        if (data.layout === "resize") {
            const before = cellAt(0, data.column).width;
            const initial = checkCells(data.rule, data.column, false);
            compare(initial.overflow, 0, "The wider initial column displays every ordinary rule text unchanged");
            widths("narrow");
            verify(cellAt(0, data.column).width < before, "The same live numeric column genuinely becomes narrower without rebuilding the project");
        } else if (data.layout === "narrow")
            widths("narrow");
        const result = checkCells(data.rule, data.column, data.layout === "narrow" || data.layout === "resize");
        if (data.layout === "wide") {
            compare(result.overflow, 0, "Ordinary value and uncertainty text is retained whenever the complete text fits");
            verify(result.fitting > 0, "The fit-preserving control includes real nonempty numeric cells");
        }
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "The numeric column reaches a real rendered frame");
        const capture = PatternProof.capture(appWindow, "uncertainty-" + data.tag);
        verify(capture.openGL && capture.saved, "Numeric-column witnesses retain actual OpenGL captures");
    }
    function tooltipShows(cell, text) {
        return SettingsProof.tooltipObjects(cell).some(tip =>
            SettingsProof.tooltipOwnedBy(tip, cell) && tip.visible && tip.opened && tip.opacity >= 0.99 &&
            tip.contentItem?.visible && Render.texts(tip.contentItem).some(label => label.text.split("\n").includes(text)));
    }
    function hoverFullNumber(cell, expected, message) {
        verify(TooltipClock.movePointer(appWindow.contentItem, 1, 1), "Each hover starts outside the numeric table");
        tryVerify(() => {
            Ui.scrollIntoView(cell);
            const point = Ui.clickPoint(cell);
            return point !== null && TooltipClock.movePointer(cell, point.x, point.y) && cell.hovered;
        }, 2000, "The real pointer reaches the narrowed cell after its viewport is aligned");
        let tooltip;
        tryVerify(() => {
            tooltip = SettingsProof.tooltipObjects(cell).find(tip =>
                SettingsProof.tooltipOwnedBy(tip, cell) && TooltipClock.isTooltip(tip));
            return tooltip && (tooltip.visible || TooltipClock.arm(tooltip));
        }, 2000, "The shortened cell requests its own tooltip: " + cell.text + " from " + cell.fullText);
        if (!tooltip.visible)
            verify(TooltipClock.advance(tooltip.delay), "The hovered cell waits its actual tooltip delay");
        tryVerify(() => tooltipShows(cell, expected), 3000, message + "; expected " + expected + ", tooltip " + tooltip.text);
        mouseMove(appWindow.contentItem, 1, 1);
        tryVerify(() => !tooltipShows(cell, expected), 2000, "Leaving the numeric cell removes its full-value tooltip");
    }
    function test_full_hover_data() {
        const cases = [];
        for (const rule of ["iucr_19", "iucr_99"])
            for (const column of ["value", "su"])
                cases.push({
                    tag: rule + "-" + column,
                    rule,
                    column
                });
        return cases;
    }
    function test_full_hover(data) {
        open(data.rule, data.column);
        widths("narrow");
        const rows = Probe.rows(table.sourceModel);
        let cell = null, ref = null;
        for (let index = 0; index < rows.length; ++index) {
            const candidate = reference(rows[index].parameter, data.rule);
            const rendered = cellAt(index, data.column);
            const token = chosen(candidate, data.column);
            const roundedUncertainty = data.column === "su" && candidate.su !== Ui.numericText(token);
            if ((data.column === "value" || roundedUncertainty) && token !== "" &&
                ownWidth(rendered, token, columnPixelSize(data.column)) > room(rendered) + 0.01) {
                cell = rendered;
                ref = candidate;
                break;
            }
        }
        verify(cell !== null && ref !== null, "The full-hover witness reaches an actual overflowing saved NCAF number under the current font metrics");
        const width = cell.width;
        Ui.scrollIntoView(cell);
        verify(waitForPolish(appWindow.contentItem), "The scrolled numeric hover target completes its actual layout");
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "The numeric hover target reaches a settled rendered frame");
        const binding = createTemporaryObject(widthOverride, cell, {target: cell, property: "width", value: width});
        verify(binding !== null, "The selected delegate accepts its measured narrow width after scrolling");
        tryCompare(cell, "width", width, 2000, "The actual hover target is still at the selected narrow width");
        const token = chosen(ref, data.column);
        const expectedSize = columnPixelSize(data.column);
        compare(cell.font.pixelSize, expectedSize, "The narrow NCAF cell keeps the font assigned to its column");
        verify(ownWidth(cell, token, expectedSize) > room(cell) + 0.01 && !cell.text.includes("…"),
               "The ordinary token is too wide and the narrow cell avoids an ellipsis");
        compare(cell.text, ncafVisibleText(cell, ref, data.column),
                "The narrow NCAF cell displays the independently rounded digits for its available width");
        if (data.column === "value") {
            const popup = Ui.parameterPopup(test, cell);
            const editor = Ui.parameterValue(test, cell, popup);
            Ui.focusParameter(test, editor);
            tryVerify(() => Ui.numericText(editor.text) === ref.value, 2000,
                      "Clicking the narrowed editable cell gives its complete saved value");
            popup.close();
            return;
        }
        Preferences.toolTipLevel = "All";
        hoverFullNumber(cell, String(ref.su), "Hovering the read-only uncertainty shows its complete plain value");
    }
    function reportTexts() {
        Ui.click(test, Probe, appWindow, "appBar.tab.report");
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1,
                  3000, "Report reaches the real viewport before inspecting its preview");
        const preview = Ui.find(Ui.page(appWindow), "report.preview", true);
        verify(preview !== null, "The Report page has its live preview");
        tryVerify(() => preview.model.parameters?.length > 0, 15000,
                  "The live preview builds its parameter model");
        const actual = preview.model.parameters;
        const texts = [];
        // The Report always uses IUCr 19. Project Save follows the selected project rule.
        for (const ref of expected.rules.iucr_19) {
            const found = actual.filter(row =>
                row.datablock === ref.block && row.uid === "instrument_profile." + ref.name);
            compare(found.length, 1, "Each independent bank and asymmetry identity addresses exactly one Report parameter");
            const row = found[0];
            compare(row.value, ref.value, "The Report model retains the independently authored number");
            // Value cells use file precision. The unsplit text uses the item's five-significant-digit
            // display format for a value without an uncertainty.
            if (ref.su === null) {
                compare(row.su, null, "A parameter without a saved uncertainty has no uncertainty in the Report model");
                compare(row.text, String(Number(ref.value.toPrecision(5))), "The unsplit Report text uses display precision without an uncertainty");
            } else {
                const bracket = ref.saved.slice(ref.value_text.length);
                const exponentForm = ref.value_scientific.replace("e", bracket + "e");
                compare(row.text, Ui.shorterRoundedNumber(ref.saved, exponentForm),
                        "The unsplit Report text keeps the independently rounded bracketed uncertainty");
            }
            compare(row.value_cell, chosen(ref, "value"), "The Report shows the independently rounded value in its shorter form");
            compare(row.su_cell ?? "", chosen(ref, "su"), "The Report shows the independently rounded uncertainty or leaves it blank");
            texts.push([row.text, row.value_cell, row.su_cell ?? ""]);
        }
        return texts;
    }
    function savedTexts(rule) {
        for (const ref of expected.rules[rule]) {
            const text = SettingsProof.text(location, "experiments/" + ref.block + ".edi");
            const token = text.match(new RegExp("^_instrument_profile\\." + ref.name + "\\s+(\\S+)", "m"));
            verify(token !== null, "The saved project retains every independently inventoried asymmetry parameter");
            compare(token[1], ref.saved, "Saving retains the s.u. rule's complete decimal text without display-only scientific conversion");
        }
    }
    function test_persisted_and_report_data() {
        return ["iucr_19", "iucr_99"].map(rule => ({
                    tag: rule,
                    rule
                }));
    }
    function test_persisted_and_report(data) {
        open(data.rule);
        verify(Session.save(), "The ordinary NCAF project saves through the actual application writer");
        savedTexts(data.rule);
        const before = reportTexts();
        showAnalysis();
        tryCompare(table, "count", expected.rules[data.rule].length, 2000, "Returning to Analysis keeps the selected asymmetry rows");
        compare(table.sourceModel.categoryFilter, "@peakAsymmetry", "Returning to Analysis preserves the real category filter");
        const parameters = JSON.stringify(Probe.rows(table.sourceModel).map(row => [row.parameter.value, row.parameter.uncertainty, row.parameter.free]));
        widths("narrow");
        cellAt(table.count - 1, "su");
        compare(JSON.stringify(Probe.rows(table.sourceModel).map(row => [row.parameter.value, row.parameter.uncertainty, row.parameter.free])), parameters, "Narrowing display columns preserves every stored value, uncertainty and free flag");
        compare(Session.project.modified, false, "A display-only column-width edit does not dirty the saved scientific project");
        compare(reportTexts(), before, "The Report retains identical rule text after a live numeric-column resize");
        verify(Session.save(), "A project with narrow numeric columns remains saveable through the real application writer");
        savedTexts(data.rule);
    }
    function openLatp(rule) {
        location = SettingsProof.copyProject(Probe.repoUrl("docs/user/cli/pd-xray-cwl_latp_scan-4f/project"));
        const experimentFile = "experiments/bm01.edi";
        let text = SettingsProof.text(location, experimentFile);
        for (const ref of expected.latp[rule]) {
            const pattern = new RegExp("^(" + ref.phase + "[ \\t]+)\\S+([ \\t]+\\S+)$", "m");
            verify(pattern.test(text), "The actual LATP scan declares each of the three linked-structure scales");
            text = text.replace(pattern, (_, prefix, fraction) => prefix + ref.token + fraction);
        }
        verify(SettingsProof.write(location, experimentFile, text), "The LATP scan receives the owner's three value magnitudes and independently authored uncertainty seams");
        verify(Session.openProject(location), "The actual LATP scan with authored scale uncertainties loads through Session");
        Session.project.suRule = rule;
        tryCompare(Session.project, "calculating", false, 15000, "The LATP scan finishes its real initial calculation");
        showAnalysis();
        table.sourceModel.nameFilter = "scale";
        tryCompare(table, "count", expected.latp[rule].length, 2000, "The actual Analysis filter retains exactly the three LATP phase scales");
    }
    function latpReference(parameter, rule) {
        compare(parameter.uid, "linked_structure.scale", "The LATP witness addresses actual linked-structure scale parameters");
        const found = expected.latp[rule].find(ref => ref.phase === parameter.rowLabel);
        verify(found !== undefined, "Every shown LATP scale belongs to its independently named structure");
        fuzzyCompare(parameter.value, found.value, found.value * 1e-12, "The actual LATP scale has the owner-supplied value magnitude");
        fuzzyCompare(parameter.uncertainty, found.su, found.su * 1e-12, "The LATP uncertainty is the authored rounding seam rather than a fitted-output pin");
        return found;
    }
    function narrowLatpCell(cell, text) {
        const narrowRoom = Math.floor(ordinaryWidth(cell, text) * 0.6);
        const width = narrowRoom + cell.leftPadding + cell.rightPadding;
        const binding = createTemporaryObject(widthOverride, cell, {target: cell, property: "width", value: width});
        verify(binding !== null, "The real LATP uncertainty delegate accepts a narrower width");
        tryCompare(cell, "width", width, 2000, "The LATP uncertainty reaches its narrower live layout");
        return binding;
    }
    // The forms a narrow cell may show for a number written with a power of ten: its own digits, then fewer, never
    // fewer than two, in the same font (ADR-0017).
    function narrowForms(number, text) {
        const digits = text.split("×")[0].replace(/[^0-9]/g, "").length;
        const forms = [text];
        for (let kept = digits - 1; kept >= 2; --kept)
            forms.push(Ui.scientificText(number.toExponential(kept - 1)));
        return forms;
    }
    function test_latp_own_exponent_data() {
        const cases = [];
        for (const rule of ["iucr_19", "iucr_99"])
            for (const layout of ["default", "narrow"])
                cases.push({
                    tag: rule + "-" + layout,
                    rule,
                    layout
                });
        return cases;
    }
    function test_latp_own_exponent(data) {
        openLatp(data.rule);
        const rows = Probe.rows(table.sourceModel), failures = [];
        let overflow = 0;
        rows.forEach((row, index) => {
            const ref = latpReference(row.parameter, data.rule);
            const value = cellAt(index, "value");
            const cell = cellAt(index, "su");
            const wanted = chosen(ref, "su");
            const binding = data.layout === "narrow" ? narrowLatpCell(cell, wanted) : null;
            const exceeds = ordinaryWidth(cell, wanted) > room(cell) + 0.5;
            if (exceeds)
                overflow++;
            for (const [name, number, forms] of [["uncertainty", cell, narrowForms(ref.su, wanted)],
                                                 ["value", value, narrowForms(ref.value, chosen(ref, "value"))]]) {
                // The longest form with room for it, or the shortest one, which the column clips.
                const right = forms.find(text => ownWidth(number, text) <= room(number) + 0.01) ?? forms[forms.length - 1];
                if (number.text !== right)
                    failures.push(ref.phase + ": " + name + " " + number.text + " expected " + right);
                // The s.u. column has the smaller hint size (ADR-0140); neither column shrinks it further.
                if (number.font.pixelSize !== (name === "value" ? Style.Sizes.fontPixelSize : Style.Sizes.textMinorPixelSize))
                    failures.push(ref.phase + ": the " + name + " left the table's font size");
                if (number.truncated === true || /…|\.\./.test(number.text))
                    failures.push(ref.phase + ": the " + name + " lost characters to an ellipsis");
                if (ownWidth(number, right) <= room(number) && number.contentWidth > room(number) + 0.5)
                    failures.push(ref.phase + ": the " + name + " exceeds its column although a form fits");
            }
            if (binding !== null)
                binding.when = false;
        });
        if (data.layout === "narrow")
            verify(overflow > 0, "The forced-narrow LATP column has less room than a full-size selected token needs");
        compare(failures.length, 0, "Each LATP uncertainty keeps its font and the longest form its column has room for: " + failures.join("; "));
    }
    function test_latp_full_hover_data() {
        return ["iucr_19", "iucr_99"].map(rule => ({
                    tag: rule,
                    rule
                }));
    }
    function test_latp_full_hover(data) {
        openLatp(data.rule);
        Preferences.toolTipLevel = "All";
        const rows = Probe.rows(table.sourceModel);
        for (let index = 0; index < rows.length; ++index) {
            const ref = latpReference(rows[index].parameter, data.rule);
            const cell = cellAt(index, "su");
            const wanted = chosen(ref, "su");
            const binding = narrowLatpCell(cell, wanted);
            const forms = narrowForms(ref.su, wanted);
            const best = forms.find(text => ownWidth(cell, text) <= room(cell) + 0.01) ?? forms[forms.length - 1];
            compare(cell.text, best, "The narrow LATP cell uses the longest uncertainty form its column can show");
            compare(cell.font.pixelSize, Style.Sizes.textMinorPixelSize, "The narrow LATP uncertainty keeps its column's font size");
            Ui.scrollIntoView(cell);
            verify(waitForPolish(appWindow.contentItem), "The scrolled LATP uncertainty target completes its actual layout");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The LATP uncertainty target reaches a settled rendered frame");
            hoverFullNumber(cell, ref.full_su, "Hovering the compact LATP uncertainty shows its full authored value");
            binding.when = false;
        }
    }
    function sidebarWidth(page) {
        Ui.waitForWorkflowPage(test, appWindow);
        const sidebar = Ui.find(Ui.page(appWindow), "workflow." + page + ".sidebarHost", true);
        verify(sidebar !== null, "The active workflow page exposes its real sidebar host");
        const left = sidebar.mapToItem(appWindow.contentItem, 0, 0).x;
        const right = sidebar.mapToItem(appWindow.contentItem, sidebar.width, 0).x;
        verify(left > 0 && Math.abs(right - appWindow.contentItem.width) <= 1,
               "The landscape sidebar uses the real right edge of the application viewport: " +
               left + " to " + right + " in " + appWindow.contentItem.width);
        verify(sidebar.width > 0 && sidebar.width <= appWindow.contentItem.width / 2 + 1,
               "The landscape sidebar leaves at least half the width for the main tab row and view");
        return sidebar.width;
    }
    function test_sidebar_alignment_data() {
        return ["project", "structure", "experiment", "analysis", "report"].map(page => ({tag: page, page}));
    }
    function test_sidebar_alignment(data) {
        open("iucr_19");
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1,
                  3000, "Each workflow page enters the real viewport before measuring its sidebar");
        let previous = 0;
        for (const width of [1300, 1320, 1500, 1800, 2000]) {
            settleWindowWidth(width);
            const next = sidebarWidth(data.page);
            verify(next >= previous, "The Auto sidebar never shrinks as the landscape window grows");
            if (width === 1320) {
                const mainReserve = AppSizes.mainTabsWidth + 2 * Style.Sizes.fontPixelSize + Style.Sizes.borderThickness;
                const envelope = windowWidth => Math.min(windowWidth / 2, windowWidth - mainReserve);
                verify(next - previous <= Math.round(envelope(width) - envelope(1300)) + 1,
                    "The sidebar gains at most the room allowed after leaving the widest main tab bar and margins");
            }
            if (width === 2000)
                compare(next, previous, "A large window stops widening the sidebar after the fixed columns and breathing room fit");
            previous = next;
        }
    }
    function shownColumns(item) {
        return Render.cells(item).filter(cell => cell.visible && cell.width > 0);
    }
    function assertAlignedColumns(target) {
        function row() {
            const delegate = target.itemAtIndex(0);
            if (target !== table)
                return shownColumns(delegate);
            const value = findChild(delegate, "parameters.value.0");
            return value ? value.parent.children.filter(cell => cell.visible && cell.width > 0 &&
                       typeof cell.horizontalAlignment === "number") : [];
        }
        const x = item => item.mapToItem(target, 0, 0).x;
        function matches() {
            const header = shownColumns(target.headerItem);
            const cells = row();
            return header.length > 0 && cells.length === header.length && header.every((cell, index) =>
                Math.abs(x(cell) - x(cells[index])) < 1 && Math.abs(cell.width - cells[index].width) < 1);
        }
        tryVerify(matches, 2000, "The visible headings and their row cells reach the same geometry after layout: " +
                  JSON.stringify(shownColumns(target.headerItem).map(cell => [cell.text, x(cell), cell.width])) + " and " +
                  JSON.stringify(row().map(cell => [cell.objectName, x(cell), cell.width])));
    }

    function settleWindowWidth(width) {
        appWindow.width = width;
        tryCompare(appWindow.contentItem, "width", width, 2000, "The actual window delivers the requested width to its content");
        wait(0);
        verify(waitForPolish(appWindow.contentItem), "The resize settles before observing rendered headings and rows");
    }
    function test_analysis_adds_each_column_in_priority_order() {
        open("iucr_19");
        const order = ["", "Name", "Start", "Value", "Unit", "s.u.", "Change", "Min", "Max", "Shared", "Free"];
        const base = ["", "Name", "Value", "s.u.", "Shared", "Free"]; // The row number heading is blank.
        const priority = ["Unit", "Start", "Min", "Max", "Change"];
        const smallestLandscape = Math.ceil(AppSizes.sideBarBelowWidth);
        verify(smallestLandscape > 0 && smallestLandscape < 1800, "The visible Analysis tabs establish a usable landscape transition");
        let step = 0;
        for (let width = smallestLandscape; width <= 1800; width += 10) {
            settleWindowWidth(width);
            table.forceLayout();
            assertAlignedColumns(table);
            const header = shownColumns(table.headerItem);
            const columns = header.map(item => item.text === "" && item.keepsAlignment ? "Unit" : item.text);
            let expected = base.concat(priority.slice(0, step));
            if (width !== smallestLandscape && columns.length > expected.length) {
                verify(step < priority.length, "There are no columns beyond the full Analysis layout");
                expected.push(priority[step++]);
            }
            expected = order.filter(label => expected.includes(label));
            compare(columns, expected, "Only the next priority column joins the Analysis base as room grows at " + width);
        }
        compare(step, priority.length, "The widened Analysis table has added each optional column individually");
    }
    function test_atomic_displacement_keeps_every_column() {
        open("iucr_19");
        Ui.click(test, Probe, appWindow, "appBar.tab.structure");
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1,
                  3000, "Structure is in the actual viewport before inspecting its columns");
        Ui.expandGroup(test, Probe, appWindow, "group.atom_site_aniso");
        const adp = Ui.find(Ui.page(appWindow), "atomSiteAdps.list", true);
        verify(adp !== null && adp.count > 0, "The Structure sidebar hosts its actual Atomic displacement rows");
        settleWindowWidth(1800);
        adp.forceLayout();
        const header = shownColumns(adp.headerItem);
        const wide = header.map(item => item.text);
        assertAlignedColumns(adp);
        compare(wide.length, 10, "Atomic displacement shows row number, ID, type, Iso/eq and six tensor components");
        settleWindowWidth(960);
        adp.forceLayout();
        const narrow = shownColumns(adp.headerItem);
        compare(narrow.map(item => item.text), wide, "Atomic displacement keeps all headings and rows when space shrinks");
        assertAlignedColumns(adp);
    }
    function test_free_success_colour_data() {
        return ["Light", "Dark"].map(theme => ({
                    tag: theme,
                    theme
                }));
    }
    function test_free_success_colour(data) {
        Style.Colors.theme = data.theme === "Light" ? Style.Colors.LightTheme : Style.Colors.DarkTheme;
        open("iucr_19");
        verify(SettingsProof.publishScanSummary(Session.project), "An authored successful scan summary reaches the real status bar with a nonzero successful-file count");
        const rows = Probe.rows(table.sourceModel);
        const index = rows.findIndex(row => row.parameter.free && row.parameter.refinable && !row.parameter.outsideRange);
        verify(index >= 0, "The real Analysis table contains a free parameter whose value is not a warning");
        const cell = cellAt(index, "value");
        const outcome = findChild(appWindow, "statusBar.fit.outcome");
        verify(outcome !== null && outcome.visible, "The actual status bar displays its successful outcome");
        const success = Render.texts(outcome).find(item => item.text === "Success");
        const tick = outcome.contentItem.children[0];
        verify(success !== undefined && tick.visible && typeof tick.text === "string", "The Success word and its tick are actual visible rendered text items");
        const values = findChild(appWindow, "statusBar.fit.values");
        verify(values !== null, "The real status bar exposes the scan's rendered counts");
        const ok = Render.descendants(values).find(item => item.visible && item.keyText === "OK");
        verify(ok !== undefined && Number(ok.valueText) > 0, "The successful-file count really displays a nonzero supplied result");
        const check = ok.contentItem.children[0];
        const digits = Render.texts(ok).filter(item => /^\d$/.test(item.text));
        verify(check.visible && digits.length > 0, "The successful-file check and count digits are actually drawn");
        verify(cell.font.bold, "A real free parameter retains its bold value style in each theme");
        const ink = item => String(item.color).toLowerCase();
        const rendered = [tick, success, check].concat(digits);
        tryVerify(() => rendered.every(item => ink(item) === ink(success)), 2000, "The actual Success tick, label and successful-file count settle to the same rendered green");
        tryVerify(() => rendered.every(item => ink(item) === ink(cell)), 2000, "The bold free value shares the rendered Success tick, label and successful-file count colour in " + data.theme + ": free=" + ink(cell) + " status=" + rendered.map(ink).join(","));
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "The shared-green witness reaches a real completed frame");
        const capture = PatternProof.capture(appWindow, "free-success-green-" + data.theme);
        verify(capture.openGL && capture.saved, "Both shared-green themes retain actual OpenGL captures");
    }

    function pinnedColumnEdge(cell) {
        if (!table.scrollsInSidebar)
            return 0;
        return Array.from(cell.parent.children).slice(0, table.pinnedColumns).reduce((right, column) =>
            column.visible && column.opacity > 0 ? Math.max(right, column.mapToItem(table, column.width, 0).x) : right, 0);
    }
    function uncertaintyVisibilityFault(cell, glyphs) {
        let opacity = cell.color.a;
        for (let item = cell; item; item = item.parent) {
            opacity *= item.opacity;
            if (!item.visible || opacity < 0.99)
                return "The uncertainty is hidden at " + Ui.pointerName(item);
            if (item === table || item === appWindow.contentItem || item.clip) {
                const bounds = cell.mapToItem(item, glyphs.x, glyphs.y, glyphs.width, glyphs.height);
                if (bounds.x < -0.5 || bounds.y < -0.5 || bounds.x + bounds.width > item.width + 0.5 ||
                    bounds.y + bounds.height > item.height + 0.5)
                    return "The uncertainty is outside the visible viewport at " + Ui.pointerName(item);
            }
        }
        if (cell.mapToItem(table, glyphs.x, glyphs.y).x < pinnedColumnEdge(cell) - 0.5)
            return "The uncertainty is under a pinned column";
        for (const x of [glyphs.x + 0.5, glyphs.x + glyphs.width / 2, glyphs.x + glyphs.width - 0.5])
            for (const y of [glyphs.y + 0.5, glyphs.y + glyphs.height / 2, glyphs.y + glyphs.height - 0.5]) {
                const cover = Ui.pointerCover(appWindow, cell, {x, y}, true);
                if (cover)
                    return "The uncertainty is covered by " + cover;
            }
        return "";
    }
    function revealUncertainty(cell, glyphs, fault) {
        const range = table.contentWidth - table.width;
        const bar = table.children.find(item => item.orientation === Qt.Horizontal && typeof item.policy === "number");
        verify(table.scrollsSideways && range > 0 && bar?.interactive && bar.enabled && Ui.rendered(bar) && Ui.rendered(bar.contentItem),
               fault + "; there is no usable horizontal scrollbar");
        const before = table.contentX;
        const center = cell.mapToItem(table, glyphs.x + glyphs.width / 2, glyphs.y).x;
        const viewportCenter = (table.width + pinnedColumnEdge(cell)) / 2;
        const wanted = Math.max(table.originX, Math.min(table.originX + range, before + center - viewportCenter));
        const thumb = bar.contentItem;
        const point = Qt.point(thumb.width / 2, thumb.height / 2);
        let opacity = thumb.color?.a ?? 1;
        for (let item = thumb; item; item = item.parent)
            opacity *= item.opacity;
        verify(opacity > 0 && Ui.visiblePointerPoint(appWindow, thumb, point) !== null,
               "The horizontal scrollbar thumb is visible at the press point");
        compare(Ui.pointerCover(appWindow, thumb, point), "", "The horizontal scrollbar thumb is clear at the press point");
        const start = thumb.mapToItem(bar, point.x, point.y);
        const travel = bar.width - bar.leftPadding - bar.rightPadding - thumb.width;
        verify(travel > 0 && Math.abs(wanted - before) > 0.5, fault + "; the scrollbar cannot bring the uncertainty into view");
        const deadline = Date.now() + 2000;
        mouseDrag(bar, start.x, start.y, travel * (wanted - before) / range, 0);
        tryVerify(() => Math.abs(table.contentX - before) > 0.5 && !table.moving,
                  Math.max(1, deadline - Date.now()), "Dragging the real horizontal scrollbar moves the table and settles");
        appWindow.update();
        const remaining = deadline - Date.now();
        verify(remaining > 0 && waitForRendering(table, remaining), "The whole uncertainty is drawn within the scroll deadline");
    }
    function uncertaintyGlyphs(cell, value, minimum) {
        fuzzyCompare(Ui.numericText(cell.text), value, 1e-18,
                     "The Joint table displays the independently rounded LATP uncertainty");
        compare(cell.font.pixelSize, Style.Sizes.textMinorPixelSize, "The uncertainty keeps the normal s.u. font size");
        ownWidth(cell, cell.text, Style.Sizes.textMinorPixelSize);
        const width = Math.max(metrics.advanceWidth, metrics.tightBoundingRect.width, cell.contentWidth);
        verify(!cell.truncated && width <= room(cell) + 0.5,
               "The LATP uncertainty " + cell.text + " needs " + width + " px in " + room(cell) +
               " px of cell room at the " + minimum + " px Manual sidebar minimum, sideways scroll " + table.scrollsSideways);
        return Qt.rect(cell.width - cell.rightPadding - width,
                       cell.topPadding + (cell.height - cell.topPadding - cell.bottomPadding - cell.contentHeight) / 2,
                       width, cell.contentHeight);
    }

    function test_joint_uncertainty_at_manual_minimum() {
        const mode = Preferences.sideBarWidthMode;
        const manualWidth = Preferences.sideBarManualWidth;
        try {
            Preferences.sideBarWidthMode = "auto";
            openLatp("iucr_19");
            Session.project.analysis.fittingMode = "joint";
            tryCompare(Session.project.analysis, "fittingMode", "joint", 2000, "The scan's fitting mode is Joint");
            settleWindowWidth(1600);

            // The same minimum that a drag of the Manual sidebar handle can save.
            const minimum = Math.round(20 * Style.Sizes.fontPixelSize);
            Preferences.sideBarManualWidth = minimum;
            Preferences.sideBarWidthMode = "manual";
            tryVerify(() => !Style.Sizes.sideBarBelow && Style.Sizes.sideBarWidth === minimum,
                      2000, "The landscape Analysis sidebar reaches its Manual minimum");
            verify(Math.abs(sidebarWidth("analysis") - minimum) < 1, "The sidebar host has the width a user can drag to");
            verify(waitForPolish(table), "The Joint Parameters table finishes layout at the Manual minimum");

            const rows = Probe.rows(table.sourceModel);
            const index = rows.findIndex(row => row.parameter.rowLabel === "latp");
            verify(index >= 0, "The Joint table contains the authored LATP scale");
            const ref = latpReference(rows[index].parameter, "iucr_19");
            fuzzyCompare(ref.su, 8.09e-9, 1e-18, "The witness is a saved uncertainty of order 9 × 10⁻⁹");
            const cell = cellAt(index, "su");
            const shared = findChild(table.headerItem, "parameters.sharedHeader");
            const free = findChild(table.headerItem, "parameters.freeHeader");
            verify(shared && shared.visible && free && free.visible, "The narrow Joint table keeps Shared and Free");
            Ui.scrollIntoView(cell);
            appWindow.update();
            verify(waitForRendering(table), "The Joint Parameters table is drawn at the Manual minimum");
            verify(!Style.Sizes.sideBarBelow && Math.abs(sidebarWidth("analysis") - minimum) < 1,
                   "The drawn Joint table stays in the landscape sidebar at its Manual minimum");
            const value = Number(ref.su_text);
            let glyphs = uncertaintyGlyphs(cell, value, minimum);
            const fault = uncertaintyVisibilityFault(cell, glyphs);
            if (fault) {
                revealUncertainty(cell, glyphs, fault);
                const sidebar = Ui.find(Ui.page(appWindow), "workflow.analysis.sidebarHost", true);
                verify(!Style.Sizes.sideBarBelow && sidebar && Math.abs(sidebar.width - minimum) < 1,
                       "Scrolling keeps the landscape sidebar at its Manual minimum");
                glyphs = uncertaintyGlyphs(cell, value, minimum);
            }
            compare(uncertaintyVisibilityFault(cell, glyphs), "", "All glyphs of the uncertainty are visible in the viewport");
        } finally {
            Preferences.sideBarManualWidth = manualWidth;
            Preferences.sideBarWidthMode = mode;
        }
    }
}
