// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as Style
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/TooltipSettings.js" as Tooltips
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/RenderedTable.js" as Render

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

    FontMetrics { id: numberMetrics }
    Component {
        id: temporaryBinding
        Binding {}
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

    function restingText(stored, hasSu, table) {
        // The authored uncertainty uses eight decimals; six significant digits give five here.
        const decimals = hasSu ? 8 : table ? 5 : stored.split(".")[1].length;
        const rounded = Number(stored).toFixed(decimals);
        return hasSu ? rounded : rounded.replace(/\.?0+$/, "");
    }

    function compareRestingText(control, width, expected, message, differences, lower = 0, upper = Infinity) {
        let table = control.parent;
        while (table && table.objectName !== "parameters.list")
            table = table.parent;
        let columns;
        let layout;
        try {
            if (table) {
                // Set the Value column allocation for the header and every delegate.
                const valueColumn = table.columnKinds.indexOf("value", table.columnKinds.indexOf("value") + 1);
                verify(valueColumn >= 0, "The Analysis table declares a Value column beside Start");
                tryVerify(() => !table.measureRunning && !table.refitting && !table.columnFitLife.queued
                          && ApplicationInfo.sameColumnWidths(table.columns, table.wantedColumns),
                          2000, "The original column allocation has settled");
                columns = Array.from(table.columns);
                const resized = columns.slice();
                const nameColumn = table.columnKinds.indexOf("name");
                resized[nameColumn] += columns[valueColumn] - width;
                resized[valueColumn] = width;
                table.columns = resized;
                tryVerify(() => Math.abs(table.columnWidths[valueColumn] - width) < 0.6
                          && Math.abs(control.width - width) < 0.6 && !table.measureRunning && !table.refitting
                          && !table.columnFitLife.queued, 2000, "The table settles with the declared Value column width");
            } else {
                layout = temporaryBinding.createObject(test, {target: control, property: "width", value: width});
            }
            verify(waitForPolish(app), "The resting control has finished its layout");
            app.update();
            verify(waitForRendering(control), "The resting number reaches a frame at the declared width");
            verify(Math.abs(control.width - width) < 0.6, "The drawn control retains the requested width");
            const room = control.width - control.leftPadding - control.rightPadding;
            if (table)
                console.info("Drawn Value column:", control.width, "text room:", room, "text:", control.text);
            verify(lower <= room + 0.01 && room < upper, "The drawn control has the authored text budget");
            tryVerify(() => Render.glyphInk(control, control, numberMetrics, control.text)?.paints,
                      2000, "The resting number paints in the real visible control");
            if (differences !== undefined) {
                if (control.text !== expected)
                    differences.push(message + ": " + control.text + ", expected " + expected);
            } else {
                tryCompare(control, "text", expected, 2000, message);
            }
            compare(control.font.pixelSize, Style.Sizes.fontPixelSize, "The number uses the normal font size");
            verify(control.contentWidth <= room + 0.01, "The resting text fits inside the control's drawn text area");
        } finally {
            if (columns) {
                table.columns = columns;
            } else if (layout) {
                layout.when = false;
                layout.destroy();
            }
        }
    }

    function checkRoomy(control, stored, hasSu, table, differences) {
        // Declare enough width for all digits with a generous reserve for the unit and field chrome.
        const width = table ? 115 : 240;
        const expected = restingText(stored, hasSu, table);
        numberMetrics.font = control.font;
        const needed = numberMetrics.advanceWidth(expected);
        verify(needed <= width - (table ? 24 : 72), "The expected number fits the roomy witness");
        compareRestingText(control, width, expected, "Roomy resting value keeps every prescribed digit",
                           differences, needed);
    }

    function checkNarrowCell(cell, stored, differences) {
        // Put the Value column's usable room between the authored three- and four-place forms.
        const expected = Number(stored).toFixed(3);
        const longer = Number(stored).toFixed(4);
        numberMetrics.font = cell.font;
        const shortWidth = numberMetrics.advanceWidth(expected);
        const longWidth = numberMetrics.advanceWidth(longer);
        verify(shortWidth < longWidth, "The next decimal place needs more room");
        const padding = cell.leftPadding + cell.rightPadding;
        compareRestingText(cell, padding + (shortWidth + longWidth) / 2, expected,
                           "Narrow resting value rounds to the longest number that fits", differences,
                           shortWidth, longWidth);
    }

    function checkAfterEdit(control, full, table) {
        app.contentItem.forceActiveFocus();
        tryCompare(control, "activeFocus", false, 2000, "Hover checks the real input after it leaves editing focus");
        Ui.scrollIntoView(control);
        tryCompare(control.item, "hasUncertainty", false, 2000,
                   "A numeric replacement clears the old fit uncertainty");
        checkRoomy(control, full, false, table);
        if (table)
            checkNarrowCell(control, full);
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
             old: "_cell.length_a 4.026700", key: "_cell.length_a", full: "3.890790346",
             popupWithSu: "3.89079035"},
            {page: "experiment", group: "instrument", name: "instrument.setup_wavelength",
             file: "experiments/experiment.edi", old: "_instrument.setup_wavelength 1.540560",
             key: "_instrument.setup_wavelength", full: "1.540790346", popupWithSu: "1.54079035"}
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
        const differences = [];
        checkRoomy(field, data.full, data.hasSu, false, differences);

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
        checkRoomy(cell, data.full, data.hasSu, true, differences);
        checkNarrowCell(cell, data.full, differences);
        const popup = Ui.parameterPopup(test, cell);
        const editor = Ui.parameterValue(test, cell, popup);
        Ui.focusParameter(test, editor);
        // The owner's 10 December digits table uses the .edi spelling when an s.u. is present.
        const popupText = data.hasSu ? data.popupWithSu : data.full;
        const openedText = editor.text;
        if (openedText !== popupText)
            differences.push("Original Analysis popup: " + openedText + ", expected " + popupText);
        keyClick(Qt.Key_Escape);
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
        compare(differences, [], "The fields and popup use the prescribed display precision");
    }
}
