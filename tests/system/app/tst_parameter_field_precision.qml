// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/TooltipSettings.js" as Tooltips
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ParameterFieldPrecision"
    when: windowShown
    property var app
    property string oldTooltips
    property int oldDelay

    Component {
        id: application
        Main { width: 1440; height: 900; visible: true }
    }

    function init() {
        oldTooltips = Tooltips.level(Preferences);
        oldDelay = Preferences.toolTipDelay;
        Tooltips.setLevel(Preferences, "Off");
        Preferences.toolTipDelay = 0;
        app = application.createObject(null);
        verify(app !== null, "The precision check uses the real application window");
        app.width = 1440;
        app.height = 900;
        tryCompare(AppSizes, "appWidth", 1440, 5000,
            "The release actor reaches its declared desktop width after restoring window settings");
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        Tooltips.setLevel(Preferences, oldTooltips);
        Preferences.toolTipDelay = oldDelay;
    }

    function page(name) {
        Ui.click(test, Probe, app, "appBar.tab." + name);
        Ui.waitForWorkflowPage(test, app);
        const current = Ui.page(app);
        Ui.selectSidebarTab(test, current, "basic");
        return current;
    }

    function snapshot(project, item) {
        return [item.value, item.uncertainty, item.hasUncertainty, item.free, project.modified, project.canUndo];
    }

    function tableCell(item) {
        const analysis = page("analysis");
        const list = Ui.find(analysis, "parameters.list", true);
        verify(list !== null, "The Analysis page exposes its real parameter table");
        list.sourceModel.variability = ParameterFilterModel.All;
        list.sourceModel.nameFilter = item.name;
        let index = -1;
        tryVerify(() => {
            index = Probe.rows(list.sourceModel).findIndex(row => row.parameter === item);
            return index >= 0;
        }, 2000, "The table has a row for the exact parameter from the field");
        list.positionViewAtIndex(index, ListView.Contain);
        let cell;
        tryVerify(() => (cell = Ui.find(list, "parameters.value." + index, true)) !== null,
                  2000, "The matching live table cell finishes layout");
        return cell;
    }

    function editOneDigit(editor, item, full) {
        const position = full.length - 2;
        const expected = full.slice(0, position) + "8" + full.slice(position + 1);
        verify(full[position] !== "8", "The chosen final-place digit changes on the authored value");
        editor.select(position, position + 1);
        verify(SettingsProof.key(editor, Qt.Key_8), "The focused editor receives one real digit");
        tryCompare(editor, "text", expected, 2000, "One digit changes without rounding any of the other digits");
        verify(SettingsProof.key(editor, Qt.Key_Return), "Return commits the one-digit edit through the real editor");
        tryVerify(() => item.value === Number(expected), 2000,
                  "The stored parameter differs only at the digit that was edited");
        return expected;
    }

    function idleText(control, stored, hasSu, table) {
        const value = Number(stored);
        // Both fixtures have one digit before the point and an uncertainty of 0.00000012 when present.
        const decimals = hasSu ? 8 : table ? 5 : stored.split(".")[1].length;
        for (let places = decimals; places >= 0; --places) {
            const rounded = value.toFixed(places);
            const candidate = hasSu || places === 0 ? rounded : rounded.replace(/\.?0+$/, "");
            if (control.fullMetrics.advanceWidth(candidate) <= control.room + 0.01)
                return candidate;
        }
        fail("No rounded decimal for " + stored + " fits " + control.objectName + " at its normal size");
    }

    function checkAfterEdit(control, stored, hasSu, table, failures) {
        app.contentItem.forceActiveFocus();
        tryCompare(control, "activeFocus", false, 2000, "Hover checks the real input after it leaves editing focus");
        Ui.scrollIntoView(control);
        verify(waitForPolish(app), "The idle control finishes layout before measuring its text");
        verify(waitForRendering(control), "The committed number is drawn before the idle text is observed");
        const expected = idleText(control, stored, hasSu, table);
        const actual = control.text;
        if (actual !== expected) {
            const mismatch = control.objectName + " (committed " + stored + "): idle " + JSON.stringify(actual) +
                             ", expected " + JSON.stringify(expected);
            failures.push(mismatch);
            console.warn(mismatch);
        }
        verify(control.fullMetrics.advanceWidth(actual) <= control.room + 0.01 &&
               control.font.pixelSize === control.fullMetrics.font.pixelSize,
               "The idle display fits at its normal size: actual " + JSON.stringify(actual) +
               ", expected " + JSON.stringify(expected));
        checkHoverIsClosed(control);
        const popup = Ui.parameterPopup(test, control);
        const editor = Ui.parameterValue(test, control, popup);
        Ui.focusParameter(test, editor);
        if (editor.text !== stored)
            failures.push(control.objectName + ": reopened popup " + JSON.stringify(editor.text) +
                          ", expected full stored text " + JSON.stringify(stored));
        popup.close();
        tryCompare(popup, "visible", false, 2000, "The precision check waits until the edited control's popup has closed");
    }

    function checkHoverIsClosed(control) {
        compare(Tooltips.level(Preferences), "Off", "Hover texts are disabled at None");
        Ui.scrollIntoView(control);
        verify(waitForPolish(app), "The current field settles inside its real hover viewport");
        const point = Ui.clickPoint(control);
        verify(point !== null, "The parameter has an exposed pointer target");
        mouseMove(app.contentItem, 10, app.contentItem.height / 2);
        mouseMove(control, point.x, point.y);
        tryVerify(() => SettingsProof.tooltipObjects(control).some(tip => tip.requested
            && SettingsProof.tooltipOwnedBy(tip, control)), 2000,
            "The actual parameter hover handler requests its tooltip under the pointer");
        verify(!SettingsProof.tooltipObjects(control).some(tip => tip.visible &&
                  SettingsProof.tooltipOwnedBy(tip, control)), "The parameter's hover text stays closed at None");
    }

    function test_idle_notation_follows_value_data() {
        return [
            {tag: "boundary-exponent", token: "1e-4", value: 0.0001, text: "0.0001"},
            {tag: "boundary-decimal", token: "0.0001", value: 0.0001, text: "0.0001"},
            {tag: "trailing-zero", token: "0.000120", value: 0.00012, text: "0.00012"},
            {tag: "absolute-su", token: "0.0000037(0.00000000809)", value: 0.0000037,
             text: "3.700×10⁻⁶", su: 0.00000000809}
        ];
    }

    function test_idle_notation_follows_value(data) {
        const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/table_display"));
        const file = "experiments/experiment.edi", prefix = "_instrument.calib_twotheta_offset ";
        const original = SettingsProof.text(location, file);
        verify(original.includes(prefix + "0\n"), "The fixture has one identifiable angle-offset field");
        verify(SettingsProof.write(location, file, original.replace(prefix + "0\n", prefix + data.token + "\n")),
               "The input file contains the independently authored spelling");
        const projectFile = SettingsProof.text(location, "project.edi");
        verify(SettingsProof.write(location, "project.edi", projectFile + "\n_su_format.rule iucr_19\n"),
               "The project explicitly selects the uncertainty rule used by the expected text");
        verify(Session.openProject(location), "The real application opens the authored value");
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "All workflow pages are ready for the field and Analysis table measurements");
        const experiment = page("experiment");
        Ui.expandGroup(test, Probe, app, "group.instrument");
        const field = Ui.find(experiment, "instrument.calib_twotheta_offset", true);
        verify(field !== null, "The real instrument offset field is present");
        const item = field.item;
        compare(item.value, data.value, "The fixture supplied the expected value independently of its spelling");
        compare(item.hasUncertainty, data.su !== undefined, "The reader keeps the uncertainty separately from the value");
        if (data.su !== undefined)
            compare(item.uncertainty, data.su, "The reader retained the authored absolute uncertainty");
        field.width = 380;
        verify(waitForPolish(field), "The field has room to show its full idle precision");
        const fieldText = field.text;
        const cell = tableCell(item);
        compare(Ui.numericText(cell.text), data.value, "The Analysis table shows the same physical value");
        compare(cell.text, data.text, "The idle Analysis table follows the value and the uncertainty rule");
        compare(fieldText, data.text, "The idle parameter field obeys the same notation as the table");
        verify(SettingsProof.text(location, file).includes(prefix + data.token + "\n"),
               "Reading either display preserves the exact saved spelling and uncertainty");
    }

    function test_generated_parameter_cells_follow_value_data() {
        return [
            {tag: "boundary", token: "1e-4", text: "0.0001"},
            {tag: "trailing-zero", token: "0.000120", text: "0.00012"},
            {tag: "absolute-su", token: "0.0000037(0.00000000809)", text: "3.700(9)×10⁻⁶"}
        ];
    }

    function test_generated_parameter_cells_follow_value(data) {
        // live_examples: copy the published WISH input to exercise the shipped bank order.
        const location = SettingsProof.copyProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project"));
        const name = "wish_2_9", file = "experiments/wish.edi";
        const row = "Ho2BaCuO5 0 1 0 -11201() 546.053() ";
        const original = SettingsProof.text(location, file);
        const start = original.indexOf("data_" + name + "\n");
        const end = original.indexOf("\ndata_", start + 1);
        verify(start >= 0, "The file names the specific WISH bank used in the precision test");
        const block = original.slice(start, end < 0 ? original.length : end);
        const authored = row + "406.912()";
        verify(block.includes(authored) && block.indexOf(authored) === block.lastIndexOf(authored),
               "The named bank has one independently identified reflection input row");
        verify(SettingsProof.write(location, file, original.slice(0, start) +
                   block.replace(authored, row + data.token) + (end < 0 ? "" : original.slice(end))),
               "Only the named bank receives the authored token in its actual loop category");
        const projectFile = SettingsProof.text(location, "project.edi");
        verify(SettingsProof.write(location, "project.edi", projectFile.replace("_su_format.rule iucr_99", "_su_format.rule iucr_19")),
               "The fixture declares the uncertainty rule used by the expected text");
        verify(Session.openProject(location), "The authored loop opens in the real WISH project: " + Session.lastError);
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "All workflow pages are ready for generated table input");
        const experiment = page("experiment");
        const project = Session.project;
        const bank = project.bankLabels.indexOf(name);
        verify(bank >= 0, "The authored WISH bank is selectable by its name");
        project.currentBank = bank;
        tryVerify(() => project.currentBank === bank && project.currentExperiment.name === name,
                  2000, "Experiment displays the named WISH bank whose reflection was edited");
        Ui.click(test, Probe, app, "sideBar.tab.extras");
        Ui.expandGroup(test, Probe, app, "group.special_reflection");
        const tableName = "generated.special_reflection.list";
        let cell, table;
        tryVerify(() => {
            table = Ui.find(experiment, tableName, true);
            cell = Ui.find(experiment, "generated.special_reflection.calib_d_to_tof_offset.0", true);
            return table !== null && cell !== null && table.count > 0;
        }, 5000, "The selected bank renders the actual generated reflection row and parameter column");
        compare(Probe.rows(table.sourceModel)[0].values.slice(0, 4), ["Ho2BaCuO5", "0", "1", "0"],
                "The compared cell belongs to the Ho2BaCuO5 reflection with indices 0 1 0");
        compare(cell.shown, data.text, "The idle generated cell follows magnitude and uncertainty independently of the input token");
        verify(SettingsProof.text(location, file).includes(row + data.token),
               "Displaying the generated cell preserves the input token in the project");
    }

    function test_display_and_full_precision_data() {
        const rows = [
            {page: "structure", group: "cell", name: "cell.length_a", file: "structures/structure.edi",
             old: "_cell.length_a 4.026700", key: "_cell.length_a", full: "3.890790346"},
            {page: "experiment", group: "instrument", name: "instrument.setup_wavelength",
             file: "experiments/experiment.edi", old: "_instrument.setup_wavelength 1.540560",
             key: "_instrument.setup_wavelength", full: "1.540790346"}
        ];
        return rows.map(row => [false, true].map(hasSu => Object.assign({}, row, {
            tag: row.page + (hasSu ? "-with-su" : "-without-su"), hasSu
        }))).reduce((all, part) => all.concat(part), []);
    }

    function test_display_and_full_precision(data) {
        const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/table_display"));
        const original = SettingsProof.text(location, data.file);
        verify(original.includes(data.old), "The precision fixture replaces one known parameter line");
        const token = data.full + (data.hasSu ? "(0.00000012)" : "()");
        verify(SettingsProof.write(location, data.file, original.replace(data.old, data.key + " " + token)),
               "The project file receives the independently authored full value and optional uncertainty");
        verify(Session.openProject(location), "The project opens with the authored parameter");
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "All workflow pages are ready for parameter input");
        const project = Session.project;
        const shown = page(data.page);
        Ui.expandGroup(test, Probe, app, "group." + data.group);
        let field;
        tryVerify(() => (field = Ui.find(shown, data.name, true)) !== null, 2000,
                  "The page displays its real named parameter input");
        const item = field.item;
        compare(item.value, Number(data.full), "The input is bound to the exact authored value");
        compare(item.hasUncertainty, data.hasSu, "The input distinguishes an absent uncertainty");
        const before = snapshot(project, item);
        verify(!project.canUndo && !project.modified, "Opening the witness creates no Undo entry");
        tryCompare(field, "text", idleText(field, data.full, data.hasSu, false), 2000,
                   "The idle page field uses the precision that fits its own width");

        Ui.scrollIntoView(field);
        verify(waitForPolish(app), "The field can be hovered within the real viewport");
        checkHoverIsClosed(field);

        field.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(field, "activeFocus", true, 2000, "Focus reaches the actual field without editing it");
        tryCompare(field, "text", data.full, 2000, "The focused field shows its complete round-trip value");
        app.contentItem.forceActiveFocus();
        tryCompare(field, "activeFocus", false, 2000, "Focus leaves the field without typing a value");
        compare(snapshot(project, item), before, "Focusing and leaving changes neither the parameter nor Undo history");

        field.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(field, "text", data.full, 2000, "The focused page field starts editing from the original full value");
        const edited = editOneDigit(field, item, data.full);
        const failures = [];
        checkAfterEdit(field, edited, data.hasSu, false, failures);
        project.undo();
        tryCompare(item, "value", Number(data.full), 2000, "One Undo restores the exact page-field value");

        const cell = tableCell(item);
        verify(waitForPolish(app) && waitForRendering(cell), "The Analysis table settles before observing its starting text");
        const startingText = idleText(cell, data.full, data.hasSu, true);
        if (cell.text !== startingText)
            failures.push(cell.objectName + ": starting idle " + JSON.stringify(cell.text) +
                          ", expected " + JSON.stringify(startingText));
        const popup = Ui.parameterPopup(test, cell);
        const editor = Ui.parameterValue(test, cell, popup);
        Ui.focusParameter(test, editor);
        tryCompare(editor, "text", data.full, 2000, "The focused popup displays the full stored value before editing");
        keyClick(Qt.Key_Escape);
        tryCompare(popup, "visible", false, 2000, "Escape closes the popup completely before another click");
        compare(snapshot(project, item), before, "The popup adds no Undo entry and leaves the exact value stored");
        const editPopup = Ui.parameterPopup(test, cell);
        const editField = Ui.parameterValue(test, cell, editPopup);
        Ui.focusParameter(test, editField);
        tryCompare(editField, "text", data.full, 2000, "The fresh popup starts with every stored digit");
        const popupEdited = editOneDigit(editField, item, data.full);
        if (editPopup.visible)
            editPopup.close();
        tryCompare(editPopup, "visible", false, 2000, "The edit popup has left the window before checking the idle table cell");
        checkAfterEdit(cell, popupEdited, data.hasSu, true, failures);
        verify(failures.length === 0, "Page and table idle displays and reopened popup texts follow each committed value:\n" +
                                      failures.join("\n"));
    }
}
