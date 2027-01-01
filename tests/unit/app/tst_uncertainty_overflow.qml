import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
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
    property string originalSidebarMode
    Component {
        id: application
        Main {}
    }
    Component { id: standaloneValue; ParameterCell { z: 100 } }
    Component { id: standaloneUncertainty; NumberLabel { z: 100 } }
    TextMetrics {
        id: metrics
    }

    function init() {
        originalTheme = Style.Colors.theme;
        originalTooltipLevel = Preferences.toolTipLevel;
        originalSidebarMode = Preferences.sideBarWidthMode;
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
        Preferences.sideBarWidthMode = originalSidebarMode;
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
                token: "0.0053200000(123450)", su: 0.000012345,
                su_text: "0.000013", su_scientific: "1.3e-5"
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
    function cellAt(index, column, beforeReading = null) {
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        tryVerify(() => table.itemAtIndex(index) !== null, 2000, "Scrolling materializes the actual requested numeric row");
        if (beforeReading)
            beforeReading();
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
    function ownWidth(cell, text, pixels = cell.font.pixelSize, ink = false) {
        metrics.font = cell.font;
        metrics.font.pixelSize = pixels;
        metrics.text = text;
        return ink ? Math.max(metrics.advanceWidth, metrics.tightBoundingRect.width) : metrics.advanceWidth;
    }
    function chosen(ref, column) {
        if (column === "value" && ref.su === null && ref.value !== 0 &&
            (Math.abs(ref.value) < 0.001 || Math.abs(ref.value) >= 1000))
            return Ui.threeDigitDisplay(ref.value);
        return Ui.roundedDisplay(ref[column + "_text"], ref[column + "_scientific"]);
    }
    function columnPixelSize(column) {
        return column === "value" ? Style.Sizes.fontPixelSize : Style.Sizes.textMinorPixelSize;
    }
    function plainRounded(number, digits) {
        const [mantissa, power] = number.toExponential(digits - 1).split("e");
        return Number(mantissa + "e" + power).toFixed(Math.max(0, digits - 1 - Number(power)));
    }
    function numberForms(number, text) {
        if (text === "" || number === 0)
            return {longer: [], single: [text]};
        const scientific = text.includes("×");
        const mantissa = text.split("×")[0];
        const digits = mantissa.replace(/[^0-9]/g, "").replace(/^0+/, "").length;
        if (scientific && digits === 1)
            return {longer: [], single: [text]};
        const integerDigits = mantissa.split(".")[0].replace(/^[-+]?0*/, "").length;
        const minimum = scientific ? 2 : Math.max(2, integerDigits);
        const longer = digits > 1 ? [text] : [];
        const powered = kept => Ui.scientificText(number.toExponential(kept - 1));
        // From 0.0001 to 1, as the shortened number reads, a power of ten is never drawn (ADR-0017).
        const mayPower = kept => {
            const rounded = Math.abs(Number(number.toExponential(kept - 1)));
            return rounded < 0.0001 || rounded > 1;
        };
        for (let kept = digits - 1; kept >= minimum; --kept)
            longer.push(scientific ? powered(kept) : plainRounded(number, kept));
        if (!scientific && digits > 1 && mayPower(2))
            longer.push(powered(2));
        const single = scientific || Math.abs(number) >= 10 ? [powered(1)] :
            [plainRounded(number, 1)].concat(mayPower(1) ? [powered(1)] : []);
        if (digits === 1 && !scientific)
            single.unshift(text);
        return {longer, single};
    }
    function referenceForms(ref, column) {
        const text = chosen(ref, column);
        return numberForms(column === "value" ? ref.value : Ui.numericText(text), text);
    }
    function firstFitting(cell, forms, pixels) {
        return forms.longer.concat(forms.single).find(text => ownWidth(cell, text, pixels) <= room(cell) + 0.01);
    }
    function shortestWholeWidth(cell, forms, pixels) {
        return Math.min(...forms.longer.concat(forms.single).map(text => ownWidth(cell, text, pixels, true)));
    }
    function oneDigitWidth(cell, forms, pixels) {
        const one = Math.min(...forms.single.map(text => ownWidth(cell, text, pixels, true)));
        const longer = Math.min(...forms.longer.map(text => ownWidth(cell, text, pixels)));
        verify(one + 0.02 < longer, "The font leaves room for a whole one-digit form below every longer form");
        const target = Number.isFinite(longer) ? one + Math.min(1, (longer - one) / 2) : one + 1;
        return target + cell.leftPadding + cell.rightPadding;
    }
    function numericFault(cell, forms, pixels, oneDigit = false) {
        const wanted = firstFitting(cell, forms, pixels);
        if (wanted === undefined)
            return "no whole form fits in " + room(cell) + " px (shortest needs " + shortestWholeWidth(cell, forms, pixels) + " px)";
        if (oneDigit && forms.longer.includes(wanted))
            return "the derived width still fits the longer form " + wanted;
        if (cell.text !== wanted)
            return cell.text + " expected " + wanted;
        if (cell.font.pixelSize !== pixels)
            return "the number left its column's font size";
        if (cell.truncated === true || /…|\.\./.test(cell.text) ||
            ownWidth(cell, cell.text, pixels, true) > room(cell) + 0.01 || cell.contentWidth > room(cell) + 0.5)
            return "numeric glyphs are clipped in " + room(cell) + " px";
        return "";
    }
    function wholeColumnFloor(rows, column, referenceAt) {
        return Math.ceil(Math.max(...rows.map((row, index) => {
            const ref = referenceAt(row.parameter);
            const cell = cellAt(index, column);
            return shortestWholeWidth(cell, referenceForms(ref, column), columnPixelSize(column)) + cell.leftPadding + cell.rightPadding;
        })));
    }
    function widths(kind, testedColumn = "", floor = 0) {
        const values = table.columns.slice();
        values[3] = kind === "wide" ? 130 : Math.max(44, testedColumn === "value" ? floor : 0);
        values[5] = kind === "wide" ? 100 : Math.max(35, testedColumn === "su" ? floor : 0);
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
            const forms = referenceForms(ref, column);
            if (ownWidth(cell, full, expectedSize) > room(cell) + 0.01)
                overflow++;
            else if (full !== "")
                fitting++;
            const fault = numericFault(cell, forms, expectedSize);
            if (fault)
                failures.push(ref.block + "/" + ref.name + ": " + fault);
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
        const narrow = data.layout === "narrow" || data.layout === "resize";
        // Under both rules one number is longer than its shortest form, so it has to give way in the narrow column.
        open(data.rule, narrow ? data.column : "");
        if (data.layout === "wide" || data.layout === "resize")
            widths("wide");
        // Request a narrow, readable column. The table still owns every delegate width that we measure.
        const floor = narrow ? wholeColumnFloor(Probe.rows(table.sourceModel), data.column, parameter => reference(parameter, data.rule)) : 0;
        if (data.layout === "resize") {
            const before = cellAt(0, data.column).width;
            const initial = checkCells(data.rule, data.column, false);
            compare(initial.overflow, 0, "The wider initial column displays every ordinary rule text unchanged");
            widths("narrow", data.column, floor);
            verify(cellAt(0, data.column).width < before, "The same live numeric column genuinely becomes narrower without rebuilding the project");
        } else if (narrow)
            widths("narrow", data.column, floor);
        const result = checkCells(data.rule, data.column, narrow);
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
    function pointAtNumber(cell) {
        Ui.scrollIntoView(cell);
        const point = Ui.clickPoint(cell);
        return point !== null && TooltipClock.movePointer(cell, point.x, point.y) && cell.hovered;
    }
    function hoverFullNumber(cell, expected, message) {
        verify(TooltipClock.movePointer(appWindow.contentItem, 1, 1), "Each hover starts outside the numeric table");
        tryVerify(() => pointAtNumber(cell), 2000, "The real pointer reaches the narrowed cell after its viewport is aligned");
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
    function popupValueFault(editor, value) {
        if (Ui.numericText(editor.displayText) !== value)
            return "the popup does not display the full saved value on opening";
        const first = editor.positionToRectangle(0);
        const last = editor.positionToRectangle(editor.text.length);
        const left = editor.leftPadding, right = editor.width - editor.rightPadding;
        if (!editor.visible || editor.opacity < 0.99 || first.x < left - 0.5 || last.x > right + 0.5 ||
            editor.contentWidth > room(editor) + 0.5 || ownWidth(editor, editor.displayText, editor.font.pixelSize, true) > room(editor) + 0.5)
            return "the full value has glyphs outside the editor viewport";
        for (let ancestor = editor.parent; ancestor; ancestor = ancestor.parent) {
            if (!ancestor.clip && ancestor !== appWindow.contentItem)
                continue;
            const glyphs = editor.mapToItem(ancestor, first.x, first.y, last.x - first.x, first.height);
            if (glyphs.x < -0.5 || glyphs.x + glyphs.width > ancestor.width + 0.5 ||
                glyphs.y < -0.5 || glyphs.y + glyphs.height > ancestor.height + 0.5)
                return "the popup clips the full value outside its editor";
        }
        return "";
    }
    function test_full_hover(data) {
        open(data.rule, data.column);
        widths("narrow");
        const value = data.column === "value";
        const authored = value ? expected.rules[data.rule][0] : expected.rules[data.rule].find(row =>
            row.block === "wish_2_9" && row.name === "decay_beta_0");
        const rows = Probe.rows(table.sourceModel);
        const index = rows.findIndex(row => row.parameter.blockName === authored.block &&
                                     row.parameter.uid === "instrument_profile." + authored.name);
        verify(index >= 0, "The full-number witness reaches the authored NCAF delegate");
        const ref = reference(rows[index].parameter, data.rule);
        const cell = cellAt(index, data.column);
        const forms = referenceForms(ref, data.column);
        const pixels = columnPixelSize(data.column);
        Ui.scrollIntoView(cell);
        verify(waitForPolish(appWindow.contentItem), "The scrolled numeric hover target completes its actual layout");
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "The numeric hover target reaches a settled rendered frame");
        if (value) {
            verify(TooltipClock.movePointer(appWindow.contentItem, 1, 1), "The editable value hover starts outside the table");
            tryVerify(() => pointAtNumber(cell), 2000, "The real pointer reaches the editable value in its table cell");
        }
        const fault = numericFault(cell, forms, pixels);
        if (value) {
            // Editable cells show the full value on opening; a second press into the editor could change what is shown.
            const popup = Ui.parameterPopup(test, cell);
            const editor = Ui.parameterValue(test, cell, popup);
            compare(popupValueFault(editor, ref.value), "", "The first press reveals the whole saved value in the editor");
            popup.close();
        } else {
            Preferences.toolTipLevel = "All";
            hoverFullNumber(cell, String(ref.su), "Hovering the read-only uncertainty shows its complete plain value");
        }
        compare(fault, "", "The authored NCAF number draws a whole permitted form at the table's width");
    }
    function test_one_digit_width() {
        const rule = "iucr_99";
        open(rule, "value");
        const authored = expected.rules[rule][0];
        const rows = Probe.rows(table.sourceModel);
        const row = rows.find(candidate => candidate.parameter.blockName === authored.block &&
                              candidate.parameter.uid === "instrument_profile." + authored.name);
        verify(row !== undefined, "The standalone value uses the authored NCAF parameter");
        const value = reference(row.parameter, rule);
        const su = expected.latp[rule][0];
        const parent = appWindow.contentItem;
        const valueCell = createTemporaryObject(standaloneValue, parent,
                                                {item: row.parameter, x: 16, y: 80, height: Style.Sizes.tableRowHeight});
        const uncertaintyCell = createTemporaryObject(standaloneUncertainty, parent,
                                                      {number: chosen(su, "su"), basePixelSize: columnPixelSize("su"),
                                                       x: 16, y: 120, height: Style.Sizes.tableRowHeight});
        verify(valueCell && uncertaintyCell, "The controlled width uses real value and uncertainty cells outside the table");
        const faults = [];
        for (const [cell, ref, column] of [[valueCell, value, "value"], [uncertaintyCell, su, "su"]]) {
            const forms = referenceForms(ref, column);
            const pixels = columnPixelSize(column);
            verify(forms.longer.length > 0, "The standalone " + column + " starts with a longer form");
            cell.width = oneDigitWidth(cell, forms, pixels);
            appWindow.update();
            verify(waitForRendering(cell), "The standalone " + column + " draws at the controlled width");
            const fault = numericFault(cell, forms, pixels, true);
            if (fault)
                faults.push(column + ": " + fault);
        }
        compare(faults, [], "The controlled width draws a whole one-digit form for Value and s.u.");
    }
    // A table keeps its own number of digits (ADR-0017 §21): the Report gives a value without an uncertainty the five
    // significant digits the dictionary has for these items in its text. Its parameter table and the saved file keep
    // every digit, as in 26.21.
    function reported(ref) {
        const plain = Math.abs(ref.value) >= 0.001 && Math.abs(ref.value) < 1000;
        return ref.su === null && plain ? String(Number(ref.value.toPrecision(5))) : chosen(ref, "value");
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
            // The unsplit text uses the item's precision inside the decimal range.
            if (ref.su === null) {
                compare(row.su, null, "A parameter without a saved uncertainty has no uncertainty in the Report model");
                compare(row.text, reported(ref), "The unsplit Report text uses the Report's own precision and the fixed notation boundary");
            } else {
                const bracket = ref.saved.slice(ref.value_text.length);
                const exponentForm = ref.value_scientific.replace("e", bracket + "e");
                compare(row.text, Ui.roundedDisplay(ref.saved, exponentForm),
                        "The unsplit Report text keeps the independently rounded bracketed uncertainty");
            }
            compare(row.value_cell, chosen(ref, "value"), "The Report's table shows the value with every digit, or as its uncertainty rounds it");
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
        location = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-xray-cwl_latp_scan-4f/project"));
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
    function compactSidebarFault(wideWidth) {
        if (Style.Sizes.sideBarBelow)
            return "the Analysis sidebar is below the chart";
        const page = Ui.page(appWindow);
        const sidebar = Ui.find(page, "workflow.analysis.sidebarHost", true);
        const pane = Ui.find(page, "workflow.analysis.mainContent", true);
        if (!sidebar || !pane)
            return "the Analysis sidebar or chart pane is missing";
        const root = appWindow.contentItem;
        const side = sidebar.mapToItem(root, 0, 0, sidebar.width, sidebar.height);
        const view = pane.mapToItem(root, 0, 0, pane.width, pane.height);
        const beside = side.x >= view.x + view.width - 1 || view.x >= side.x + side.width - 1;
        const overlap = Math.min(side.y + side.height, view.y + view.height) - Math.max(side.y, view.y);
        if (!beside || overlap <= 1)
            return "the Analysis sidebar is not beside the chart";
        const compact = AppSizes.sideBarSteps.compact;
        if (Preferences.sideBarWidthMode !== "compact" || !(compact > 0) || side.width >= wideWidth || Math.abs(side.width - compact) >= 1)
            return "the actual sidebar is " + side.width + " px, expected the " + compact + " px Compact preset";
        return "";
    }
    function test_latp_own_exponent(data) {
        const narrow = data.layout === "narrow";
        if (narrow)
            appWindow.width = 1600;
        Preferences.sideBarWidthMode = "auto";
        openLatp(data.rule);
        const rows = Probe.rows(table.sourceModel), failures = [];
        let wideWidth = 0;
        if (narrow) {
            const timeLeft = Ui.readinessDeadline(test, 2000, "the Compact Analysis sidebar");
            wideWidth = sidebarWidth("analysis", timeLeft);
            Preferences.sideBarWidthMode = "compact";
            tryVerify(() => compactSidebarFault(wideWidth) === "", timeLeft(),
                      "The real Analysis sidebar narrows to its Compact preset beside the chart");
            verify(waitForPolish(table, timeLeft()), "The LATP table finishes layout in the Compact sidebar");
            appWindow.update();
            verify(waitForRendering(table, timeLeft()), "The Compact sidebar draws the production LATP table");
        }
        const checkLayout = narrow ? () => compare(compactSidebarFault(wideWidth), "",
                                                    "Each measured LATP cell is in the drawn Compact landscape sidebar") : null;
        rows.forEach((row, index) => {
            const ref = latpReference(row.parameter, data.rule);
            for (const column of ["value", "su"]) {
                const cell = cellAt(index, column, checkLayout);
                const forms = referenceForms(ref, column);
                const pixels = columnPixelSize(column);
                const fault = numericFault(cell, forms, pixels);
                if (fault)
                    failures.push(ref.phase + "/" + column + ": " + fault);
            }
        });
        compare(failures.length, 0, "Each LATP number keeps its font and draws the longest whole form its column has room for: " + failures.join("; "));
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
            const forms = referenceForms(ref, "su");
            const pixels = columnPixelSize("su");
            Ui.scrollIntoView(cell);
            verify(waitForPolish(appWindow.contentItem), "The scrolled LATP uncertainty target completes its actual layout");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The LATP uncertainty target reaches a settled rendered frame");
            const fault = numericFault(cell, forms, pixels);
            hoverFullNumber(cell, ref.full_su, "Hovering the compact LATP uncertainty shows its full authored value");
            compare(fault, "", "The LATP uncertainty draws a whole permitted form at the table's width");
        }
    }
    function sidebarWidth(page, timeLeft = ms => ms) {
        Ui.waitForWorkflowPage(test, appWindow, null, timeLeft);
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
        const smallestLandscape = Math.ceil(AppSizes.switchWidth);
        verify(smallestLandscape > 0 && smallestLandscape < 1800, "The visible Analysis tabs establish a usable split-view transition");
        settleWindowWidth(smallestLandscape);
        const analysis = Ui.page(appWindow);
        const main = findChild(analysis, "workflow.analysis.mainContent");
        const side = findChild(analysis, "workflow.analysis.sidebarHost");
        tryVerify(() => Ui.exposed(main) && Ui.exposed(side) && side.width < appWindow.width, 2000,
                  "The column sequence starts at the first side-by-side width rather than in the full-width narrow sidebar");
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
        Ui.showSidebar(test, Probe, appWindow);
        tryCompare(AppState, "sideMoving", false, 2000, "The sidebar has finished moving");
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
}
