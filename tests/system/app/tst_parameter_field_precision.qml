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
        tryVerify(() => Ui.page(app).current && !Ui.moving(app.contentItem), 5000,
                  "The parameter page finishes entering its viewport: " + name);
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        return Ui.page(app);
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
        tryCompare(item, "value", Number(expected), 2000,
                   "The stored parameter differs only at the digit that was edited");
    }

    function test_display_and_full_precision_data() {
        const rows = [
            {page: "structure", group: "cell", name: "cell.length_a", file: "structures/structure.edi",
             old: "_cell.length_a 4.026700", key: "_cell.length_a", full: "3.890790346",
             noSu: 3.89079, su: 3.89079035},
            {page: "experiment", group: "instrument", name: "instrument.setup_wavelength",
             file: "experiments/experiment.edi", old: "_instrument.setup_wavelength 1.540560",
             key: "_instrument.setup_wavelength", full: "1.540790346", noSu: 1.54079, su: 1.54079035}
        ];
        return rows.flatMap(row => [false, true].map(hasSu => Object.assign({}, row, {
            tag: row.page + (hasSu ? "-with-su" : "-without-su"), hasSu
        })));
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
        const expected = data.hasSu ? data.su : data.noSu;
        compare(Ui.numericText(field.text), expected, "The idle field shows the authored precision rule");

        Ui.scrollIntoView(field);
        verify(waitForPolish(app), "The field can be hovered within the real viewport");
        const point = Ui.clickPoint(field);
        verify(point !== null, "The parameter field has an exposed pointer target");
        mouseMove(field, point.x, point.y);
        tryVerify(() => SettingsProof.tooltipObjects(app).some(tip => tip.visible &&
                  String(tip.text).includes(data.full)), 2500,
                  "Hovering the rounded field displays every authored digit even with help tooltips Off");

        field.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(field, "activeFocus", true, 2000, "Focus reaches the actual field without editing it");
        tryCompare(field, "text", data.full, 2000, "The focused field shows its complete round-trip value");
        app.contentItem.forceActiveFocus();
        tryCompare(field, "activeFocus", false, 2000, "Focus leaves the field without typing a value");
        compare(snapshot(project, item), before, "Focusing and leaving changes neither the parameter nor Undo history");

        field.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(field, "text", data.full, 2000, "The focused page field starts editing from the original full value");
        editOneDigit(field, item, data.full);
        app.contentItem.forceActiveFocus();
        project.undo();
        tryCompare(item, "value", Number(data.full), 2000, "One Undo restores the exact page-field value");

        const cell = tableCell(item);
        compare(Ui.numericText(cell.text), expected,
                "The Analysis table shows the same independently expected precision for this parameter");
        const popup = Ui.parameterPopup(test, cell);
        const editor = Ui.parameterValue(test, cell, popup);
        compare(Ui.numericText(editor.text), Number(data.full), "The Analysis popup keeps every authored digit");
        Ui.focusParameter(test, editor);
        tryCompare(editor, "text", data.full, 2000, "The popup editor keeps the full value while focused");
        popup.close();
        tryCompare(popup, "opened", false, 2000, "Closing leaves the popup without editing");
        compare(snapshot(project, item), before, "The popup adds no Undo entry and leaves the exact value stored");
        const editPopup = Ui.parameterPopup(test, cell);
        const editField = Ui.parameterValue(test, cell, editPopup);
        Ui.focusParameter(test, editField);
        tryCompare(editField, "text", data.full, 2000, "The popup starts editing from the original full value");
        editOneDigit(editField, item, data.full);
        if (editPopup.opened)
            editPopup.close();
    }
}
