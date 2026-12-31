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
        Ui.waitForWorkflowPage(test, app);
        return Ui.selectSidebarTab(test, Ui.page(app), "basic");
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
        if (editor.text === full) {
            editor.select(position, position + 1);
            verify(SettingsProof.key(editor, Qt.Key_8), "The focused editor receives one real digit");
        } else {
            // The popup rounds by the original uncertainty. Type the full authored edit into it.
            editor.selectAll();
            for (const digit of expected) {
                const key = digit === "." ? Qt.Key_Period : Qt.Key_0 + Number(digit);
                verify(SettingsProof.key(editor, key), "The popup receives each authored digit");
            }
        }
        tryCompare(editor, "text", expected, 2000, "One digit changes without rounding any of the other digits");
        verify(SettingsProof.key(editor, Qt.Key_Return), "Return commits the one-digit edit through the real editor");
        tryVerify(() => item.value === Number(expected), 2000,
                  "The stored parameter differs only at the digit that was edited");
        return expected;
    }

    function idleText(control, stored, hasSu, table) {
        // These values have one integer digit, so six significant digits give five decimal places.
        // The authored uncertainty uses eight decimal places.
        const decimals = hasSu ? 8 : table ? 5 : stored.split(".")[1].length;
        for (let places = decimals; places >= 0; --places) {
            const rounded = Number(stored).toFixed(places);
            const candidate = hasSu || places === 0 ? rounded : rounded.replace(/\.?0+$/, "");
            if (control.fullMetrics.advanceWidth(candidate) <= control.room + 0.01)
                return candidate;
        }
        fail("No rounded decimal for " + stored + " fits " + control.objectName + " at its normal size");
    }

    function checkAfterEdit(control, full, table) {
        app.contentItem.forceActiveFocus();
        tryCompare(control, "activeFocus", false, 2000, "Hover checks the real input after it leaves editing focus");
        Ui.scrollIntoView(control);
        tryCompare(control.item, "hasUncertainty", false, 2000,
                   "A numeric replacement clears the old fit uncertainty");
        verify(waitForPolish(app), "The resting control has finished its layout");
        const expected = idleText(control, full, false, table);
        tryCompare(control, "text", expected, 2000, "Resting text uses the committed value, current uncertainty and available width");
        verify(control.fullMetrics.advanceWidth(control.text) <= control.room + 0.01 &&
               control.font.pixelSize === control.fullMetrics.font.pixelSize,
               "The resting text fits at its normal font size");
        checkHoverIsClosed(control);
        const popup = Ui.parameterPopup(test, control);
        const editor = Ui.parameterValue(test, control, popup);
        Ui.focusParameter(test, editor);
        tryCompare(editor, "text", full, 2000, "Clicking the edited control shows every stored digit");
        popup.close();
        tryCompare(popup, "visible", false, 2000, "The precision check leaves the edited control's popup closed");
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
        verify(waitForPolish(app), "The resting field has its normal width");
        const differences = [];
        const firstText = idleText(field, data.full, data.hasSu, false);
        if (field.text !== firstText) {
            differences.push("Original field: " + field.text + ", expected " + firstText
                + ", text room " + field.room + " px, drawable room "
                + (field.fittedRoom + field.unitsGiven) + " px, longer text width "
                + field.fullMetrics.advanceWidth(firstText) + " px");
        }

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
        checkAfterEdit(field, edited, false);
        project.undo();
        tryCompare(item, "value", Number(data.full), 2000, "One Undo restores the exact page-field value");

        const cell = tableCell(item);
        verify(waitForPolish(app), "The Analysis cell has its own resting width");
        const firstTableText = idleText(cell, data.full, data.hasSu, true);
        if (cell.text !== firstTableText)
            differences.push("Original Analysis cell: " + cell.text + ", expected " + firstTableText);
        const popup = Ui.parameterPopup(test, cell);
        const editor = Ui.parameterValue(test, cell, popup);
        Ui.focusParameter(test, editor);
        const openedText = editor.text;
        if (openedText !== data.full)
            differences.push("Original Analysis popup: " + openedText + ", expected all digits " + data.full);
        popup.close();
        tryCompare(popup, "visible", false, 2000, "Closing leaves the popup without editing");
        compare(snapshot(project, item), before, "The popup adds no Undo entry and leaves the exact value stored");
        const editPopup = Ui.parameterPopup(test, cell);
        const editField = Ui.parameterValue(test, cell, editPopup);
        Ui.focusParameter(test, editField);
        tryCompare(editField, "text", openedText, 2000, "A no-edit dismissal preserves the popup's original value");
        compare(editOneDigit(editField, item, data.full), edited,
                "The popup commits the same precise edit as the page field");
        if (editPopup.visible)
            editPopup.close();
        tryCompare(editPopup, "visible", false, 2000, "The edit popup closes before checking the idle table cell");
        checkAfterEdit(cell, edited, true);
        compare(differences, [], "Original values follow the resting-text and full editor precision rules");
    }
}
