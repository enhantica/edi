import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import IntegerUncertaintyReference 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "IntegerUncertaintyPrecision"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    Component {
        id: valueCell
        ParameterCell {
            x: 200
            y: 100
            z: 10000
            width: 300
            height: 30
        }
    }
    Component {
        id: uncertaintyCell
        NumberLabel {
            property var parameterItem
            x: 200
            y: 150
            z: 10000
            width: 300
            height: 30
            number: NumberText.error(parameterItem.uncertainty, 0, parameterItem.value)
        }
    }
    function init() {
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Integer precision checks host actual shared numeric components");
        verify(waitForRendering(appWindow.contentItem), "The integer precision window renders before inspecting numbers");
    }
    function cleanup() {
        appWindow.destroy();
        Session.closeProject();
        Probe.releaseScratchProjects();
    }
    SignalSpy {
        id: valueChanges
        signalName: "valueTextChanged"
    }
    SignalSpy {
        id: widthChanges
        signalName: "widthChanged"
    }
    SignalSpy {
        id: fontChanges
        signalName: "fontChanged"
    }
    function openIntegers(first, second) {
        const directory = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/analysis_filters/project"));
        const file = "experiments/east.edi";
        const original = SettingsProof.text(directory, file);
        verify(original.includes("c0 0 4.0()") && original.includes("c1 1 2.0"), "Transition inputs address both independently named background coefficients");
        verify(SettingsProof.write(directory, file, original.replace("c0 0 4.0()", "c0 0 " + first.token).replace("c1 1 2.0", "c1 1 " + second.token)), "Transition inputs use independently authored integer values and uncertainties");
        verify(Session.openProject(directory), "The integer transition project loads through the production parser");
        const parameters = Probe.rows(Session.project.parameters).map(row => row.parameter);
        const items = ["c0", "c1"].map(label => parameters.find(item => item.blockName === "east" && item.uid === "background.coef" && item.rowLabel === label));
        verify(items.every(item => item !== undefined), "Both transition witnesses reach their independently named parameter identities");
        return items;
    }
    function watchStableCell(cell) {
        for (const spy of [valueChanges, widthChanges, fontChanges]) {
            spy.target = cell;
            verify(spy.valid, "Transition observers attach to real production cell notification signals");
            spy.clear();
        }
    }
    function chosen(ref, column) {
        return Ui.roundedDisplay(ref[column + "_text"], ref[column + "_scientific"]);
    }
    function compareStableCell(cell, width, expected) {
        compare(cell.width, width, "A precision transition retains the same cell width without resizing");
        tryCompare(cell, "text", expected, 2000, "The same cell displays the independently chosen rounded token after the transition");
        compare(cell.valueText, expected, "The retained integer display binding carries the newly chosen token");
        verify(valueChanges.count > 0, "The chosen token refreshes when the rule or uncertainty changes");
        compare(widthChanges.count, 0, "The chosen text refresh needs no width notification");
        compare(fontChanges.count, 0, "Changing the scientific text leaves the normal table font unchanged");
    }
    function test_rule_transition_data() {
        return [
            {
                tag: "19-to-99-and-back",
                from: "iucr_19",
                to: "iucr_99"
            },
            {
                tag: "99-to-19-and-back",
                from: "iucr_99",
                to: "iucr_19"
            }
        ];
    }
    function test_rule_transition(data) {
        const references = JSON.parse(Probe.readFile("tests/fixtures/uncertainty_display/expected.json")).integers;
        const before = references[data.from][0], after = references[data.to][0];
        compare(before.value_text, after.value_text, "The independent rule witnesses deliberately share the ordinary spelling");
        verify(chosen(before, "value") !== chosen(after, "value"), "The independent rule witnesses select different full integer tokens");
        const items = openIntegers(before, before);
        Session.project.suRule = data.from;
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        const analysis = Ui.page(appWindow);
        const cell = valueCell.createObject(analysis, {
            item: items[0]
        });
        verify(cell !== null, "The transition retains an actual ParameterCell on the loaded Analysis page");
        tryCompare(cell, "text", chosen(before, "value"), 2000, "The retained cell starts with the independently selected rounded form");
        compare(cell.font.pixelSize, cell.fullMetrics.font.pixelSize, "The canonical spelling is drawn in the normal table font");
        const width = cell.width;
        for (const rule of [data.to, data.from]) {
            watchStableCell(cell);
            Ui.click(test, Probe, appWindow, "appBar.tab.project");
            Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
            Ui.expandGroup(test, Probe, appWindow, "group.su_format");
            const picker = Ui.control(Probe, appWindow, "project.suRule");
            verify(picker !== null, "The live Project page exposes its standard uncertainty rule selector");
            appWindow.requestActivate();
            picker.forceActiveFocus();
            tryCompare(picker, "activeFocus", true, 2000, "The actual Project rule selector receives keyboard focus");
            verify(SettingsProof.key(picker, Qt.Key_Home), "The Project selector receives a real Home key event");
            if (rule === "iucr_99")
                verify(SettingsProof.key(picker, Qt.Key_Down), "The Project selector receives a real Down key event");
            verify(SettingsProof.key(picker, Qt.Key_Return), "The Project selector commits its rule through a real Return key event");
            tryCompare(Session.project, "suRule", rule, 2000, "The Project selector applies the independently requested uncertainty rule");
            Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
            compare(Ui.page(appWindow), analysis, "Returning to Analysis retains the same already loaded page");
            compare(cell.item, items[0], "Changing the project rule retains the same parameter item and cell");
            compareStableCell(cell, width, chosen(references[rule][0], "value"));
        }
    }
    function test_metadata_transition_data() {
        const references = JSON.parse(Probe.readFile("tests/fixtures/uncertainty_display/expected.json")).integers.iucr_19;
        const cases = [];
        for (const route of ["uncertainty", "item"])
            for (const reverse of [false, true])
                cases.push({
                    tag: route + (reverse ? "-fine-to-coarse" : "-coarse-to-fine"),
                    route,
                    before: references[reverse ? 2 : 0],
                    after: references[reverse ? 0 : 2]
                });
        return cases;
    }
    function test_metadata_transition(data) {
        compare(data.before.value, data.after.value, "The independent transition witnesses retain the identical stored value");
        compare(data.before.value_text, data.after.value_text, "The independent transition witnesses retain the identical plain spelling");
        verify(chosen(data.before, "value") !== chosen(data.after, "value"), "Different uncertainties select independent tokens despite equal plain text");
        const items = openIntegers(data.before, data.after);
        Session.project.suRule = "iucr_19";
        const cell = valueCell.createObject(appWindow.contentItem, {
            item: items[0]
        });
        verify(cell !== null, "Metadata transitions use the actual production parameter cell");
        tryCompare(cell, "text", chosen(data.before, "value"), 2000, "The original metadata selects the independent rounded token");
        compare(cell.font.pixelSize, cell.fullMetrics.font.pixelSize, "The retained cell draws the original token in the normal table font");
        const width = cell.width;
        watchStableCell(cell);
        if (data.route === "uncertainty") {
            verify(IntegerPrecision.setUncertainty(items[0], data.after.su), "The core uncertainty alone changes and publishes on the retained ParameterItem");
            compare(cell.item, items[0], "An uncertainty publication retains the original ParameterItem identity");
        } else {
            verify(items[0] !== items[1], "The replacement route supplies another independently parsed ParameterItem");
            cell.item = items[1];
            compare(cell.item, items[1], "The retained cell now holds the other ParameterItem identity");
        }
        compareStableCell(cell, width, chosen(data.after, "value"));
        compare(cell.item.value, data.after.value, "The metadata transition preserves the independently specified stored integer");
        compare(cell.item.uncertainty, data.after.su, "The metadata transition reaches the independently specified uncertainty");
    }
    function test_precision_data() {
        const references = JSON.parse(Probe.readFile("tests/fixtures/uncertainty_display/expected.json")).integers;
        const cases = [];
        for (const rule of ["iucr_19", "iucr_99"])
            for (const ref of references[rule])
                for (const column of ["value", "su"])
                    cases.push({
                        tag: rule + "-" + ref.value + "-su" + ref.su + "-" + column,
                        rule,
                        ref,
                        column
                    });
        return cases;
    }
    function test_precision(data) {
        const directory = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/analysis_filters/project"));
        const file = "experiments/east.edi";
        const original = SettingsProof.text(directory, file);
        verify(original.includes("c0 0 4.0()"), "The authored integer witness addresses the known background coefficient");
        verify(SettingsProof.write(directory, file, original.replace("c0 0 4.0()", "c0 0 " + data.ref.token)), "The disposable input receives an independently specified integer and uncertainty");
        verify(Session.openProject(directory), "The authored integer precision project loads through the actual parser");
        Session.project.suRule = data.rule;
        const item = Probe.rows(Session.project.parameters).map(row => row.parameter).find(parameter => parameter.blockName === "east" && parameter.uid === "background.coef" && parameter.rowLabel === "c0");
        verify(item !== undefined, "The integer precision witness reaches its independently named parameter");
        compare(item.value, data.ref.value, "The core retains the independently authored integer value");
        compare(item.uncertainty, data.ref.su, "The core retains the independently authored integer uncertainty");
        const cell = data.column === "value" ? valueCell.createObject(appWindow.contentItem, {
            item
        }) : uncertaintyCell.createObject(appWindow.contentItem, {
            parameterItem: item
        });
        verify(cell !== null, "The integer witness uses the production value or uncertainty component");
        const token = chosen(data.ref, data.column);
        tryCompare(cell, "text", token, 2000, "A wide cell displays the independently selected rounded integer token");
        const wideSize = cell.font.pixelSize;
        const ink = cell.contentWidth;
        verify(ink > 2, "The authored integer token needs more than a one-pixel allocation");
        cell.width = cell.leftPadding + cell.rightPadding + 1;
        verify(waitForPolish(cell), "The unchanged cell completes its narrower layout");
        compare(cell.font.pixelSize, wideSize, "The narrow value and uncertainty cells keep the normal table font");
        const integer = Number(data.ref[data.column + "_text"]);
        // A narrow cell never shows more digits than the wide one: 9×10⁵ gains no zero that the uncertainty does not support.
        const digits = token.split("×")[0].replace(/[^0-9]/g, "").length;
        const scientific = Ui.scientificText(integer.toExponential(token.includes("×") ? Math.min(1, digits - 1) : 1));
        // No entire token can fit in one pixel. A plain integer can drop only
        // the fractional zeros beyond its first two significant digits.
        const plain = Math.abs(integer) < 10 && token.includes(".") ? integer.toFixed(1) : String(integer);
        // Where two digits would be cut the cell shows one (ADR-0017, 21); here only if that drops nothing but a zero.
        const one = integer.toExponential(0);
        const single = Number(one) === integer ? Ui.scientificText(one) : scientific;
        if (token.includes("×"))
            compare(cell.text, scientific, "A narrowed scientific integer keeps at most two significant digits and its exponent");
        else
            verify([plain, scientific, single].includes(cell.text),
                   "A narrowed plain integer keeps its whole digits or is written with a power of ten: " + cell.text);
        verify(!cell.text.includes("…"), "Unavoidably narrow numeric text never substitutes an ellipsis");
        cell.width = 300;
        compare(cell.font.pixelSize, wideSize, "Widening retains the same table font");
        compare(cell.text, token, "The same chosen token survives widening");
        compare(item.value, data.ref.value, "Numeric display preserves every stored integer value");
        compare(item.uncertainty, data.ref.su, "Numeric display preserves every stored integer uncertainty");
    }
}
