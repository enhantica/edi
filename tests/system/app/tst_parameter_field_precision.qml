// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import "../../unit/app/TooltipSettings.js" as Tooltips
import "../../unit/app/RenderedTable.js" as Render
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
        Ui.waitForWorkflowPage(test, app);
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
        const heading = Render.cells(list.headerItem)[3];
        compare(heading?.text, "Value", "The fourth Analysis column is Value");
        verify(Math.abs(heading.mapToItem(list, 0, 0).x - cell.mapToItem(list, 0, 0).x) < 1,
               "The exact parameter's cell is under Value");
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

    function checkAfterEdit(control, full, pageField) {
        app.contentItem.forceActiveFocus();
        tryCompare(control, "activeFocus", false, 2000, "Hover checks the real input after it leaves editing focus");
        Ui.scrollIntoView(control);
        // ADR-0152 clears the old s.u.; ADR-0017 §21 keeps every digit of a page value that fits.
        tryCompare(control.item, "hasUncertainty", false, 2000, "The edited value no longer carries its old s.u.");
        const rendered = control.text;
        verify(/^\d+(\.\d+)?$/.test(rendered), "The fixture's idle value is a whole plain decimal: " + rendered);
        const decimals = rendered.split(".")[1]?.length ?? 0;
        compare(Number(rendered), Number(Number(full).toFixed(decimals)),
                "The displayed decimal rounds the exact edited value at the digits shown");
        if (pageField && control.fullMetrics.advanceWidth(full) <= control.room)
            compare(rendered, full, "A page field with enough room shows the full edited value");
        if (!pageField)
            verify(rendered.replace(".", "").length <= 6, "A table cell without s.u. shows at most six digits");
        verify(control.fullMetrics.advanceWidth(control.text) < control.room &&
               control.font.pixelSize === control.fullMetrics.font.pixelSize,
               "The shortened display fits at its normal size with room to spare");
        checkHoverIsClosed(control);
        const popup = Ui.parameterPopup(test, control);
        const editor = Ui.parameterValue(test, control, popup);
        Ui.focusParameter(test, editor);
        tryCompare(editor, "text", full, 2000, "Clicking the edited control shows every stored digit");
        popup.close();
        tryCompare(popup, "visible", false, 2000, "The precision check waits until the edited control's popup has closed");
    }

    function checkHoverIsClosed(control) {
        compare(Tooltips.level(Preferences), "Off", "Hover texts are disabled at None");
        const point = Ui.clickPoint(control);
        verify(point !== null, "The parameter has an exposed pointer target");
        verify(TooltipClock.movePointer(app.contentItem, 10, app.contentItem.height / 2),
               "The pointer leaves the tested control");
        verify(TooltipClock.movePointer(control, point.x, point.y),
               "The ordinary window receives the move onto the tested control");
        const owned = () => SettingsProof.tooltipObjects(control).filter(tip =>
            SettingsProof.tooltipOwnedBy(tip, control) && typeof tip.requested === "boolean");
        tryVerify(() => owned().some(tip => tip.requested && tip.text !== ""),
                  2000, "The real hover requests this parameter's actual help text");
        verify(owned().every(tip => !tip.visible && !tip.opened),
               "The requested parameter help stays closed at None");
    }

    function test_display_and_full_precision_data() {
        const rows = [
            {page: "structure", group: "cell", name: "cell.length_a", file: "structures/structure.edi",
             old: "_cell.length_a 4.026700", key: "_cell.length_a", full: "3.890790346",
             noSu: 3.89079, su: 3.89079035, popupSu: "3.89079035", free: true},
            {page: "experiment", group: "instrument", name: "instrument.setup_wavelength",
             file: "experiments/experiment.edi", old: "_instrument.setup_wavelength 1.540560",
             key: "_instrument.setup_wavelength", full: "1.540790346", noSu: 1.54079, su: 1.54079035, popupSu: null, free: false}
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
        compare(item.free, data.free, "The cell length is Free and the wavelength is fixed, including after loading an s.u.");
        const before = snapshot(project, item);
        verify(!project.canUndo && !project.modified, "Opening the witness creates no Undo entry");
        const expected = data.hasSu ? data.su : data.noSu;
        compare(Ui.numericText(field.text), expected, "The idle field shows the authored precision rule");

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
        checkAfterEdit(field, edited, true);
        project.undo();
        tryCompare(item, "value", Number(data.full), 2000, "One Undo restores the exact page-field value");

        const cell = tableCell(item);
        compare(Ui.numericText(cell.text), expected,
                "The Analysis table shows the same independently expected precision for this parameter");
        const popup = Ui.parameterPopup(test, cell);
        const editor = Ui.parameterValue(test, cell, popup);
        // The owner's 10 December digits table makes the focused popup use the .edi spelling.
        // It leaves the mixed case of a fixed input with a loaded s.u. open.
        const popupText = data.hasSu ? data.popupSu : data.full;
        Ui.focusParameter(test, editor);
        if (popupText !== null)
            tryCompare(editor, "text", popupText, 2000, "The focused popup shows the authored .edi value for its uncertainty status");
        else
            console.info("The fixed wavelength with a loaded s.u. exercises popup focus, unchanged exit and editing. Its exact popup spelling awaits an owner decision.");
        keyClick(Qt.Key_Escape);
        tryCompare(popup, "visible", false, 2000, "Escape closes the popup completely before another click");
        compare(snapshot(project, item), before, "The popup adds no Undo entry and leaves the exact value stored");
        const editPopup = Ui.parameterPopup(test, cell);
        const editField = Ui.parameterValue(test, cell, editPopup);
        Ui.focusParameter(test, editField);
        if (popupText !== null)
            tryCompare(editField, "text", popupText, 2000, "The fresh popup starts from the same authored visible value");
        const editableText = popupText ?? editField.text;
        verify(/^\d+\.\d+$/.test(editableText), "The popup value can receive a real decimal edit");
        const popupEdited = editOneDigit(editField, item, editableText);
        if (editPopup.visible)
            editPopup.close();
        tryCompare(editPopup, "visible", false, 2000, "The edit popup has left the window before checking the idle table cell");
        checkAfterEdit(cell, popupEdited, false);
    }
}
