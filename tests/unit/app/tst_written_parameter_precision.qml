// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import "UiInteraction.js" as Ui
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "TooltipSettings.js" as Tooltips

Item {
    id: surface
    width: 1000
    height: 500
    TextMetrics {
        id: ink
    }
    Component {
        id: cellFactory
        ParameterCell { objectName: "precision.cell"; x: 40; y: 50; width: 360; height: 40 }
    }
    Component {
        id: fieldFactory
        ParameterField { objectName: "precision.field"; x: 40; y: 130; width: 360; height: 40; label: "" }
    }
    TestCase {
        id: test
        name: "WrittenParameterPrecision"
        when: windowShown

        function init() {
            failOnWarning(/.*/);
            Session.closeProject();
        }
        function cleanup() {
            Session.closeProject();
        }
        function cases() {
            // Existing independent Decimal/IUCr references, never formatter output.
            const references = JSON.parse(Probe.readFile("tests/fixtures/uncertainty_display/expected.json"));
            const integers = references.integers;
            const rows = [];
            for (const rule of ["iucr_19", "iucr_99"]) {
                for (const ref of integers[rule])
                    rows.push({tag: rule + "-" + ref.token, rule, token: ref.token,
                        value: ref.value, su: ref.su, hasSu: true, free: true,
                        written: Number(ref.value_text), scientific: ref.value_scientific});
                const decimals = references.rules[rule].filter(ref => ref.su > 0).slice(0, 3);
                const negative = references.rules[rule].find(ref => ref.su > 0 && ref.value < 0);
                verify(negative !== undefined, "The independent decimal matrix includes a negative positive-SU witness");
                decimals.push(negative);
                for (const ref of decimals)
                    rows.push({tag: rule + "-decimal-" + ref.token, rule, token: ref.token,
                        value: ref.value, su: ref.su, hasSu: true, free: true,
                        written: Number(ref.value_text), scientific: ref.value_scientific});
                // 100000 -> 1.0e5 under either rule: last place 1e4, so 2.290e7.
                for (const sign of [1, -1])
                    rows.push({tag: rule + "-signed-owner-" + sign, rule,
                        token: (sign < 0 ? "-" : "") + "22900000(100000)",
                        value: sign * 22900000, su: 100000, hasSu: true, free: true,
                        written: sign * 22900000,
                        scientific: (sign < 0 ? "-" : "") + "2.290e7"});
                // Only a written number is an uncertainty: a bare value and () have none (ADR-0152).
                for (const optional of ["", "()", "(0)"])
                    rows.push({tag: rule + "-optional-" + (optional || "fixed"), rule,
                        token: "0.0001234" + optional, value: 0.0001234, su: 0,
                        hasSu: optional === "(0)", free: optional !== "",
                        written: 0.0001234, scientific: "1.234e-4"});
                rows.push({tag: rule + "-six-digit-save", rule, token: "12345678.9()",
                    value: 12345678.9, su: 0, hasSu: false, free: true,
                    written: 12345700, scientific: "1.23457e7"});
                for (const token of ["2401", "14123.7", "0.000123", "0.00012345678"])
                    rows.push({tag: rule + "-input-" + token, rule, token: token + "()",
                        value: Number(token), su: 0, hasSu: false, free: true,
                        written: Number(Number(token).toPrecision(6))});
                rows.push({tag: rule + "-zero", rule, token: "0(0)",
                    value: 0, su: 0, hasSu: true, free: true,
                    written: 0, scientific: "0"});
                rows.push({tag: rule + "-exponent-input", rule,
                    token: "2.29e7", value: 22900000, su: 0,
                    hasSu: false, free: false, written: 22900000, scientific: "2.29e7"});
            }
            return rows;
        }
        function chosen(ref) {
            if (ref.su > 0) {
                const [mantissa, power] = ref.scientific.split("e");
                const decimals = (mantissa.split(".")[1] || "").length;
                const plain = ref.written.toFixed(Math.max(0, decimals - Number(power)));
                return Ui.shorterRoundedNumber(plain, ref.scientific);
            }
            const magnitude = Math.abs(ref.value);
            return magnitude !== 0 && (magnitude < 0.001 || magnitude >= 1000)
                ? Ui.shorterThreeDigitNumber(ref.value) : String(ref.written);
        }
        function open(ref) {
            const directory = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/table_display"));
            const file = "experiments/experiment.edi";
            const original = SettingsProof.text(directory, file);
            const anchor = "1 20.25 22900000(100000)";
            compare(original.split(anchor).length, 2, "The independent input has exactly one addressed background parameter");
            verify(SettingsProof.write(directory, file, original.replace(anchor, "1 20.25 " + ref.token)), "The ordinary parser receives the independently supplied parameter token");
            const project = SettingsProof.text(directory, "project.edi");
            verify(!project.includes("_su_format.rule"), "The independent project has no conflicting uncertainty declaration");
            verify(SettingsProof.write(directory, "project.edi", project + "\n_su_format.rule " + ref.rule + "\n"), "The project rule is an ordinary file input before opening");
            verify(Session.openProject(directory), "The written precision input opens normally: " + Session.lastError);
            const parameter = Probe.rows(Session.project.parameters).map(row => row.parameter).find(item => item.category === "background" && item.name === "intensity" && item.rowLabel === "1");
            verify(parameter !== undefined, "The normal registry supplies the exact authored background row");
            compare(parameter.value, ref.value, "The real typed item retains the independently supplied core value");
            compare(parameter.uncertainty, ref.su, "The real typed item retains the supplied numerical uncertainty");
            compare(parameter.hasUncertainty, ref.hasSu, "Optional uncertainty presence is distinct from numerical zero");
            compare(parameter.free, ref.free, "The normal parser retains the supplied free flag");
            verify(parameter.fileValue !== "", "The tested item has a genuine canonical written spelling");
            verify(Ui.numericText(parameter.fileEditValue) === ref.value,
                   "The editing spelling round-trips the independently supplied stored value");
            compare(parameter.fileValue, chosen(ref), "The published display token follows the independent rounding and length rule");
            if (ref.su > 0) {
                verify(parameter.fileSu !== "", "A positive supplied SU retains its canonical written uncertainty");
                compare(Ui.numericText(parameter.fileSu), ref.su, "The written uncertainty retains the independently supplied rounded meaning");
            }
            compare(Session.project.suRule, ref.rule, "The native project owns the requested uncertainty rule");
            compare(Session.project.modified, false, "Rendering starts from an unedited loaded project");
            return {item: parameter, directory, file, source: SettingsProof.text(directory, file)};
        }
        function state(item) {
            return JSON.stringify({value: item.value, su: item.uncertainty,
                hasSu: item.hasUncertainty, free: item.free,
                fileValue: item.fileValue, fileSu: item.fileSu});
        }
        function test_same_pair_wide_narrow_and_back_data() {
            return cases();
        }
        function test_same_pair_wide_narrow_and_back(ref) {
            const loaded = open(ref), item = loaded.item;
            const before = state(item);
            const controls = [createTemporaryObject(cellFactory, surface, {item}),
                              createTemporaryObject(fieldFactory, surface, {item})];
            for (const control of controls) {
                verify(control !== null && control.item === item, "Both supported consumers hold the same original typed parameter");
                verify(waitForPolish(control), "The actual consumer reaches its wide layout");
                const table = control === controls[0];
                const wideValue = ref.su > 0 ? ref.written : ref.value;
                const token = table ? chosen(ref) : String(wideValue);
                const wideSize = control.font.pixelSize;
                ink.font = control.fullMetrics.font;
                const widthOf = text => {
                    ink.text = text;
                    return ink.advanceWidth;
                };
                const one = Number(ref.value.toPrecision(1));
                const two = Number(ref.value.toPrecision(2));
                const shortest = (value, digits) => Math.min(widthOf(String(value)),
                    widthOf(Ui.scientificText(ref.value.toExponential(digits - 1))));
                const oneWidth = shortest(one, 1);
                const twoWidth = shortest(two, 2);
                const narrowRoom = oneWidth < twoWidth ? (oneWidth + twoWidth) / 2 : oneWidth;
                for (const narrow of [false, true, false, true, false]) {
                    control.width = narrow ? control.leftPadding + control.rightPadding + narrowRoom : 360;
                    verify(waitForPolish(control), "Each real width transition completes the existing layout gate");
                    const room = control.width - control.leftPadding - control.rightPadding;
                    const fullInk = widthOf(token);
                    if (narrow) {
                        fuzzyCompare(room, narrowRoom, 0.01, "Both actual consumers reach the measured narrow content room");
                        const rounded = [Ui.numericText(token)];
                        const digits = Math.max(2, ref.token.split("(")[0].split(/[eE]/)[0].replace(/[^0-9]/g, "").replace(/^0+/, "").length);
                        for (let figures = 2; figures <= digits; ++figures)
                            rounded.push(Number(ref.value.toPrecision(figures)));
                        if (oneWidth <= room + 0.01 && twoWidth > room + 0.01)
                            rounded.push(one);
                        verify(rounded.includes(Ui.numericText(control.text)),
                               "A narrow display keeps a whole authored value or a permitted rounding at the measured width");
                    } else {
                        verify(room >= fullInk, "The original wide viewport genuinely fits the complete canonical token");
                        if (table)
                            tryCompare(control, "text", token, 2000, "A wide table cell shows the full independently rounded token");
                        else
                            tryVerify(() => Ui.numericText(control.text) === wideValue, 2000,
                                      "A wide page field retains the popup's independently specified number");
                    }
                    compare(control.font.pixelSize, wideSize, "Both page fields and table cells retain their normal font on resize");
                    verify(!String(control.text).includes("…"), "Numeric display never substitutes an ellipsis");
                    verify(Ui.numericText(control.editText) === ref.value,
                           "Both controls retain the exact stored editing value at any width");
                    compare(state(item), before, "Narrow display never mutates the real scientific value, SU, free flag or file pair");
                    compare(control.item, item, "Resizing cannot substitute another parameter owner");
                }
            }
            if (ref.su > 0)
                compare(Ui.numericText(controls[0].text), Ui.numericText(controls[1].text),
                        "With room both controls retain the same independently rounded physical value");
            compare(SettingsProof.text(loaded.directory, loaded.file), loaded.source, "Display-only transitions never rewrite the source file");
            compare(Session.project.modified, false, "Display-only precision conversion cannot make the project dirty");
        }
        function test_rounded_value_has_help_on_hover_and_full_value_on_click_data() {
            return [
                {tag: "table-padding", component: cellFactory, full: "2401", shown: 2400},
                {tag: "field-six-digits", component: fieldFactory, full: "14123.74567", shown: 14123.7}
            ];
        }
        function test_rounded_value_has_help_on_hover_and_full_value_on_click(data) {
            const value = Number(data.full);
            const loaded = open({token: data.full + "()", value, su: 0, hasSu: false, free: true,
                                 rule: "iucr_99", written: Number(value.toPrecision(6))});
            const level = Tooltips.level(Preferences);
            const delay = Preferences.toolTipDelay;
            try {
                Tooltips.setLevel(Preferences, "All");
                Preferences.toolTipDelay = 0;
                const control = createTemporaryObject(data.component, surface, {item: loaded.item});
                verify(control && waitForPolish(control), "The real value control is laid out for hover");
                if (data.tag === "field-six-digits") {
                    tryVerify(() => Ui.numericText(control.text) === value, 2000,
                              "The page field shows the full number when it has room");
                    ink.font = control.fullMetrics.font;
                    ink.text = "14123.7";
                    control.width = control.leftPadding + control.rightPadding + Math.ceil(ink.advanceWidth) + 1;
                    verify(waitForPolish(control), "The page field lays out at a width that fits six authored digits");
                }
                tryVerify(() => Ui.numericText(control.text) === data.shown, 2000,
                          "The field and the table use their independent rounding rules");
                if (data.tag === "table-padding")
                    compare(control.text, "2400", "The table uses the ordinary integer spelling with padding zeros");
                verify(control.fullMetrics.advanceWidth(control.text) < control.room &&
                       control.font.pixelSize === control.fullMetrics.font.pixelSize,
                       "The rounded token fits without reducing the font");
                verify(TooltipClock.movePointer(surface, 10, 10), "Hover starts away from the rounded value");
                verify(TooltipClock.movePointer(control, control.width / 2, control.height / 2),
                       "The real pointer moves over the rounded value");
                tryVerify(() => SettingsProof.tooltipObjects(control).some(tip => TooltipClock.isTooltip(tip) &&
                          tip.visible && SettingsProof.tooltipOwnedBy(tip, control) && tip.text === loaded.item.toolTip),
                          3000, "Hover shows the editable parameter's help alone");
                const popup = Ui.parameterPopup(test, control);
                const editor = Ui.parameterValue(test, control, popup);
                Ui.focusParameter(test, editor);
                tryCompare(editor, "text", data.full, 2000, "Clicking reveals every stored digit in the value editor");
                popup.close();
            } finally {
                Tooltips.setLevel(Preferences, level);
                Preferences.toolTipDelay = delay;
            }
        }
        function test_nonpositive_room_keeps_canonical_then_recovers_data() {
            return [{tag: "cell", component: cellFactory}, {tag: "field", component: fieldFactory}];
        }
        function test_nonpositive_room_keeps_canonical_then_recovers(data) {
            const ref = cases().find(row => row.tag === "iucr_99-signed-owner-1");
            verify(ref !== undefined, "The allocation guard uses the independent positive-SU written pair");
            const loaded = open(ref), item = loaded.item, before = state(item);
            const control = createTemporaryObject(data.component, surface, {item});
            verify(control !== null && waitForPolish(control), "The guard exercise retains an actual typed production consumer");
            verify(!control.activeFocus, "The allocation guard is observed outside an active manual editor");
            verify(Ui.numericText(item.fileValue) === ref.written, "The allocation witness starts from the independently authored full number");
            for (const requestedRoom of [0, -1, 1, 0, -1, 1]) {
                control.width = control.leftPadding + control.rightPadding + requestedRoom;
                verify(waitForPolish(control), "Each allocation transition completes the existing layout gate");
                const room = control.width - control.leftPadding - control.rightPadding;
                ink.font = control.font;
                ink.text = item.fileValue;
                console.log("WRITTEN_PRECISION_ALLOCATION " + JSON.stringify({
                    consumer: data.tag, requestedRoom, room, width: control.width,
                    text: control.text, canonical: item.fileValue,
                    fullInk: ink.advanceWidth, state: before}));
                compare(room, requestedRoom, "The real control reaches the authored zero, negative or positive content allocation");
                verify(ink.advanceWidth > room, "The canonical token exceeds the allocation independently of the formatter under test");
                if (requestedRoom <= 0)
                    tryVerify(() => Ui.numericText(control.text) === ref.written, 2000,
                              "Nonpositive allocation preserves the independently authored canonical number");
                else
                    tryCompare(control, "text", "2.3×10⁷", 2000, "A positive narrow allocation reaches two-digit scientific notation");
                compare(control.font.pixelSize, control.fullMetrics.font.pixelSize, "The allocation guard never shrinks the normal font");
                verify(Ui.numericText(control.editText) === ref.value,
                       "Allocation guards preserve the exact stored editing value");
                compare(state(item), before, "Allocation transitions cannot mutate the original value, SU presence or free flag");
                compare(control.item, item, "Allocation transitions retain the original typed owner");
                verify(!String(control.text).includes("…"), "Unallocated and narrow text never substitute an ellipsis");
            }
            control.width = 360;
            verify(waitForPolish(control), "The existing wide allocation returns through ordinary layout");
            ink.font = control.font;
            ink.text = item.fileValue;
            verify(control.width - control.leftPadding - control.rightPadding >= ink.advanceWidth,
                "The returned original wide viewport independently fits the complete token");
            tryVerify(() => Ui.numericText(control.text) === ref.written, 2000, "Returning wide restores every significant digit of the full number");
            compare(state(item), before, "The guard exercise leaves the scientific and canonical pair exact");
            compare(SettingsProof.text(loaded.directory, loaded.file), loaded.source, "Allocation guards cannot rewrite the original source file");
            compare(Session.project.modified, false, "Allocation guards cannot make the original project dirty");
        }
        function test_font_fitting_preserves_full_token() {
            const ref = cases().find(row => row.tag === "iucr_99-signed-owner-1");
            verify(ref !== undefined, "The named width witness uses an independently specified eight-digit integer");
            const loaded = open(ref), item = loaded.item, before = state(item);
            const cell = createTemporaryObject(cellFactory, surface, {item});
            verify(cell !== null && waitForPolish(cell), "The real parameter cell completes wide layout");
            ink.font = cell.font;
            ink.text = "22900000";
            const fullWidth = ink.advanceWidth;
            ink.text = "2.3×10⁷";
            verify(ink.advanceWidth + 1 < fullWidth, "Two authored scientific digits fit where the whole integer does not");
            cell.width = Math.ceil(ink.advanceWidth) + cell.leftPadding + cell.rightPadding;
            verify(waitForPolish(cell), "The parameter cell lays out at the scientific token's width");
            tryCompare(cell, "text", "2.3×10⁷", 2000, "The real cell draws the authored two-digit scientific token");
            compare(cell.font.pixelSize, cell.fullMetrics.font.pixelSize, "The cell keeps the normal font in scientific notation");
            verify(cell.contentWidth <= cell.width - cell.leftPadding - cell.rightPadding + 1, "The complete live text fits the independently chosen available room");
            cell.width = 360;
            verify(waitForPolish(cell), "Returning to the wide cell completes the ordinary layout gate");
            tryCompare(cell, "text", "22900000", 2000, "The same cell restores every authored digit when the integer fits");
            compare(cell.font.pixelSize, cell.fullMetrics.font.pixelSize, "The wide cell keeps the same font");
            compare(state(item), before, "Width-dependent display preserves the original scientific and canonical state");
        }
        function test_noop_and_manual_draft_data() {
            const consumers = [{tag: "cell", component: cellFactory}, {tag: "field", component: fieldFactory}];
            return ["signed-owner-1", "six-digit-save"].map(witness => consumers.map(consumer => ({
                tag: consumer.tag + "-" + witness,
                component: consumer.component,
                witness
            }))).reduce((all, part) => all.concat(part), []);
        }
        function test_noop_and_manual_draft(data) {
            const ref = cases().find(row => row.tag === "iucr_99-" + data.witness);
            const loaded = open(ref), item = loaded.item, before = state(item);
            const control = createTemporaryObject(data.component, surface, {item});
            verify(control !== null && waitForPolish(control), "The actual editable consumer lays out before pointer and keyboard input");
            const openEditor = () => {
                const popup = Ui.parameterPopup(test, control);
                const editor = Ui.parameterValue(test, control, popup);
                Ui.focusParameter(test, editor);
                return {editor, popup};
            };
            let input = openEditor();
            tryVerify(() => Ui.numericText(input.editor.text) === ref.value, 2000, "The popup exposes the exact authored editing value");
            verify(SettingsProof.key(input.editor, Qt.Key_Return), "No-op editing commits through an actual window key event");
            compare(state(item), before, "Accepting an untouched full token writes no scientific value or uncertainty");
            compare(Session.project.modified, false, "No-op acceptance cannot dirty the original project");
            input.popup.close();
            tryCompare(input.popup, "visible", false, 2000, "The no-op popup finishes closing before the second pointer click");
            input = openEditor();
            verify(SettingsProof.type(input.editor, "9.125"), "Actual key events supply an uncommitted numerical draft");
            compare(input.editor.text, "9.125", "The real input contains the manual draft");
            input.popup.width -= 32;
            verify(waitForPolish(input.editor), "A width change during editing completes without bypassing the input owner");
            compare(input.editor.text, "9.125", "Display fitting cannot erase or reformat a live manual draft");
            compare(state(item), before, "A draft is not a scientific commit");
            verify(SettingsProof.key(input.editor, Qt.Key_Escape), "The original input receives a real cancel key");
            tryCompare(input.popup, "visible", false, 2000, "Escape finishes closing the value popup after cancelling its draft");
            compare(state(item), before, "Cancelling the manual draft retains the exact original pair and free flag");
            compare(Session.project.modified, false, "Cancelled manual input leaves the project unmodified");
            compare(SettingsProof.text(loaded.directory, loaded.file), loaded.source, "No-op and cancelled drafts cannot rewrite the project file");
        }
    }
}
