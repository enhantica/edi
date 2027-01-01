import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import TooltipAcceptance 1.0
import PatternPolishAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "E04Review.js" as Review
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "FitTablePolish"
    when: windowShown
    property var appWindow
    property var originalTheme
    Component {
        id: application
        Main {}
    }
    Component {
        id: measure
        FontMetrics {}
    }
    SignalSpy {
        id: currentChanges
        signalName: "currentIndexChanged"
    }
    function init() {
        originalTheme = Style.Colors.theme;
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Fit table acceptance opens the real application window");
        appWindow.width = 1280;
        appWindow.height = 768;
        verify(waitForRendering(appWindow.contentItem), "The real fit-results host renders before input");
    }
    function cleanup() {
        currentChanges.target = null;
        Session.closeProject();
        Style.Colors.theme = originalTheme;
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
    }
    function themes() {
        return [
            {
                tag: "light",
                dark: false
            },
            {
                tag: "dark",
                dark: true
            }
        ];
    }
    function open(data, hitIterationLimit = false) {
        Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
        const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fit_tables/five"));
        if (hitIterationLimit) {
            const file = "analysis/analysis.edi";
            const original = SettingsProof.text(location, file);
            const limited = original.replace("_fit_result.success true", "_fit_result.success false\n_fit_result.exit_reason max_iter");
            verify(limited !== original && SettingsProof.write(location, file, limited),
                "The saved result fixture declares the iteration-limit outcome");
        }
        verify(Session.openProject(location), "The independent saved five-bank fit opens: " + Session.lastError);
        tryCompare(Session.project, "calculating", false, 10000, "The saved fit finishes calculating before inspection");
        const dialog = findChild(appWindow, "fit.results");
        verify(dialog !== null, "The production fit-results dialog is present");
        dialog.open();
        tryCompare(dialog, "opened", true, 3000, "The real result dialog opens before inspection");
        verify(waitForPolish(dialog.contentItem), "The fit-result tables finish layout before measuring");
        return dialog;
    }
    function table(dialog, name) {
        const view = Review.find(dialog.contentItem, "fit.results." + name);
        verify(view !== null, "Each requested fit-result table has its rendered production view");
        verify(view.count > 1 && view.itemAtIndex(1) !== null, "The independent fixture materializes distinct rows for pointer and column checks");
        return view;
    }
    function frame() {
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "Each pointer observation reaches a real rendered frame");
    }
    function capture(name) {
        frame();
        const result = PatternProof.capture(appWindow, "fit-polish-" + name);
        verify(result.openGL && result.saved, "Fit-table look checks retain an actual OpenGL capture");
    }
    function test_summary_width_data() {
        return themes();
    }
    function test_summary_width(data) {
        const dialog = open(data);
        const summary = table(dialog, "list");
        const agreement = table(dialog, "agreement");
        const rows = [summary.headerItem];
        for (let i = 0; i < summary.count; ++i)
            rows.push(summary.itemAtIndex(i));
        const widths = [0, AppSizes.iconOnlyColumnWidth, 0, 0];
        for (const row of rows) {
            const cells = Render.cells(row);
            compare(cells.length, 4, "The compact summary keeps its number, icon, metric and value columns");
            for (const column of [0, 2, 3]) {
                const cell = cells[column];
                const metrics = measure.createObject(test, {
                    font: cell.font
                });
                const text = String(cell.text || "").replace(/<[^>]*>/g, "");
                widths[column] = Math.max(widths[column], Math.ceil(metrics.advanceWidth(text)) + AppSizes.fieldSpacing * 2 + (column === 3 ? Style.Sizes.fontPixelSize : 0));
                metrics.destroy();
                verify(!cell.truncated, "Content-width summary cells keep every metric and value readable");
            }
        }
        const required = widths.reduce((a, b) => a + b, 0) + Style.Sizes.tableColumnSpacing * 3 + summary.rowPadding * 2 + Style.Sizes.borderThickness * 2;
        verify(Math.abs(summary.width - Math.max(required, agreement.width)) <= 2,
            "The summary fits its own text or the wider agreement table exactly");
        capture("summary-width-" + data.tag);
    }
    function outcomeFits(value, word, advance) {
        return value.text === word && value.visible && !value.truncated
            && value.width - value.leftPadding - value.rightPadding + 0.6 >= advance;
    }
    function test_outcome_word_fits_the_rendered_dialog() {
        const dialog = open({dark: false}, true), summary = table(dialog, "list");
        const word = "Max iterations";
        const generated = Qt.createQmlObject("import edi.app; GeneratedGroup {}", appWindow.contentItem);
        verify(generated !== null, "The saved result also reaches the generated Analysis group");
        try {
            generated.categoryId = "fit_result";
            generated.source = Session.project.analysis.text;
            let exitReason;
            tryVerify(() => (exitReason = findChild(generated, "generated.fit_result.exit_reason")) !== null,
                      2000, "The generated result exposes the program's saved exit reason");
            tryCompare(exitReason, "fieldValue", word, 2000, "The generated field spells out the saved iteration-limit token");
        } finally {
            generated.destroy();
        }
        const index = Probe.rows(summary.sourceModel).findIndex(row => row.outcome === "maxIterations");
        verify(index >= 0, "The saved fit materializes its independently declared iteration-limit result");
        const valueCell = () => Review.find(summary.itemAtIndex(index), "fit.results.value." + index);
        let advance = 0;
        let narrowOverflow = "";
        for (const width of [AppSizes.minimumAppWidth, 1280]) {
            appWindow.width = width;
            tryCompare(appWindow, "width", width, 2000, "The Fit Results actor reaches each supported window width");
            frame();
            // The cells take the new width one frame after the window: wait until the outcome cell rests.
            let edge = NaN;
            tryVerify(() => {
                const before = edge, cell = valueCell();
                edge = cell === null ? NaN : cell.mapToItem(appWindow.contentItem, cell.width, 0).x;
                return edge === before;
            }, 2000, "The outcome cell comes to rest at each window width");
            const value = valueCell();
            verify(dialog.opened && value !== null, "The live dialog supplies the outcome row at each width");
            const metrics = createTemporaryObject(measure, test, {font: value.font});
            verify(metrics !== null, "The outcome's actual font can measure the full independently expected word");
            advance = metrics.advanceWidth(word);
            verify(outcomeFits(value, word, advance),
                "The outcome is drawn in full inside its own actual padded column at window width " + width);
            compare(value.horizontalAlignment, Text.AlignRight, "The outcome word uses the right-aligned text edge");
            const ink = metrics.tightBoundingRect(word);
            const origin = value.width - value.rightPadding - advance;
            for (let viewport = value; viewport; viewport = viewport.parent) {
                if (viewport.clip || viewport === appWindow.contentItem) {
                    const left = value.mapToItem(viewport, origin + ink.x, 0).x;
                    const right = value.mapToItem(viewport, origin + ink.x + ink.width, 0).x;
                    verify(left >= -0.6 && right <= viewport.width + 0.6,
                           "The complete outcome word stays inside each clipping boundary at width " + width +
                           ": " + left + " to " + right + " in " + viewport.width);
                }
            }
            const sceneX = value.mapToItem(appWindow.contentItem, value.width, 0).x;
            const sceneLeft = value.mapToItem(appWindow.contentItem, 0, 0).x;
            const summaryRight = value.mapToItem(summary, value.width, 0).x;
            verify(sceneLeft >= -0.6 && summaryRight <= summary.width + 0.6,
                   "The window and summary contain the outcome cell's left and summary edges");
            if (width === AppSizes.minimumAppWidth && sceneX > appWindow.contentItem.width + 0.6) {
                verify(sceneX - appWindow.contentItem.width <= value.rightPadding + 0.6,
                       "Only the outcome cell's right padding can extend beyond the narrow window");
                narrowOverflow = sceneX + " in " + appWindow.contentItem.width;
            }
            if (width === 1280)
                verify(sceneX <= appWindow.contentItem.width + 0.6, "The wide window contains the outcome cell");
        }

        const original = valueCell();
        original.shownNumber = word.slice(0, 3) + "…";
        compare(original.text, "Max…", "The shortened-word mutation changes the displayed text");
        verify(!outcomeFits(original, word, advance), "The outcome check rejects a pre-shortened word at the same width");
        original.refit();
        verify(outcomeFits(original, word, advance), "Refitting restores the unchanged complete outcome");

        const columns = Array.from(summary.columns);
        columns[3] = Math.floor(advance / 2);
        summary.columns = columns;
        tryVerify(() => {
            const value = valueCell();
            return value !== null && Math.abs(value.width - columns[3]) < 0.6;
        }, 2000, "The narrower reserve reaches the real outcome delegate through the summary columns");
        verify(!outcomeFits(valueCell(), word, advance),
            "The outcome check rejects the too-small reserve even with the original outcome input");
        compare(narrowOverflow, "", "The narrow window contains the outcome cell's right edge");
    }
    function test_structure_colours_data() {
        return themes();
    }
    function test_structure_colours(data) {
        const agreement = table(open(data), "agreement");
        const colour = String(AppColors.structure(0));
        for (const column of [5, 6]) {
            const icon = Review.find(agreement.headerItem, "fit.results.agreement.structure." + column);
            verify(icon !== null && icon.visible && icon.icon === ParameterNames.blockIcon("structure", 0),
                "Both phase-factor headers show the real structure icon beside the factor");
            compare(String(icon.iconColor), colour, "Each phase-factor icon uses the same structure colour as the chart");
            const point = Ui.clickPoint(icon);
            verify(point && TooltipClock.movePointer(icon, point.x, point.y), "The visible phase-factor icon receives hover");
            let tooltip;
            tryVerify(() => {
                tooltip = SettingsProof.tooltipObjects(icon.parent.parent).find(tip =>
                    TooltipClock.isTooltip(tip) && /\bncaf\b/.test(tip.text));
                return tooltip && (tooltip.visible || TooltipClock.arm(tooltip));
            }, 2000, "Hovering each phase factor requests its linked structure name");
            if (!tooltip.visible)
                verify(TooltipClock.advance(tooltip.delay), "The factor's ordinary hover delay elapses");
            tryCompare(tooltip, "visible", true, 2000, "The visible phase tooltip names ncaf");
        }
        capture("structure-colours-" + data.tag);
    }
    function test_global_columns_data() {
        return themes();
    }
    function test_global_columns(data) {
        const agreement = table(open(data), "agreement");
        compare(agreement.count, 6, "The five-bank witness includes the global row before every dataset row");
        for (let column = 0; column < 7; ++column) {
            const header = Review.find(agreement.headerItem, "fit.results.agreement.header." + column);
            verify(header !== null, "Every agreement factor has its real rendered column header");
            const global = Review.find(agreement.itemAtIndex(0), "fit.results.agreement.value.0." + column);
            verify(global !== null, "The All datasets row retains every factor cell including empty phase cells");
            for (let row = 1; row < agreement.count; ++row) {
                const cell = Review.find(agreement.itemAtIndex(row), "fit.results.agreement.value." + row + "." + column);
                verify(cell !== null, "Every dataset row retains its own cell in each factor column");
                verify(Math.abs(global.mapToItem(agreement, 0, 0).x - cell.mapToItem(agreement, 0, 0).x) <= 1, "All datasets and every dataset share each factor column's left edge");
                verify(Math.abs(global.width - cell.width) <= 1, "All datasets and dataset factor cells share the same column width");
                compare(header.horizontalAlignment, Text.AlignRight, "The number-column heading is right aligned");
                compare(cell.horizontalAlignment, Text.AlignRight, "Each dataset factor is right aligned");
                verify(Math.abs(header.mapToItem(agreement, header.width - header.rightPadding, 0).x -
                    cell.mapToItem(agreement, cell.width - cell.rightPadding, 0).x) <= 1,
                    "Each dataset factor shares its right-aligned text edge with its real column heading");
            }
        }
        capture("global-columns-" + data.tag);
    }
    function test_passive_tables_data() {
        const cases = [];
        for (const theme of themes())
            for (const name of ["list", "agreement"])
                for (const action of ["hover", "selection", "click"])
                    cases.push({
                        tag: theme.tag + "-" + name + "-" + action,
                        dark: theme.dark,
                        table: name,
                        action: action
                    });
        return cases;
    }
    function test_passive_tables(data) {
        const dialog = open(data), view = table(dialog, data.table), row = view.itemAtIndex(1);
        mouseMove(appWindow.contentItem, 2, 2);
        frame();
        frame();
        const beforePixel = PatternProof.pixel(appWindow, row, row.width - 7, row.height / 2);
        const beforeRows = JSON.stringify(Probe.rows(view.model));
        currentChanges.target = view;
        verify(currentChanges.valid, "The click witness observes the actual table current-row signal");
        currentChanges.clear();
        if (data.action === "hover") {
            mouseMove(row, row.width / 2, row.height / 2);
            frame();
            frame();
            compare(PatternProof.pixel(appWindow, row, row.width - 7, row.height / 2), beforePixel, "Moving over a read-only fit-result row does not tint or highlight it");
        } else if (data.action === "selection") {
            mouseClick(row, row.width / 2, row.height / 2, Qt.LeftButton, Qt.ControlModifier);
            frame();
            compare(view.selectedIndexes.length, 0, "Pointer selection leaves both read-only fit-result tables unselected");
            compare(PatternProof.pixel(appWindow, row, row.width - 7, row.height / 2), beforePixel, "Selecting a fit-result row never draws a selected-row background");
        } else {
            verify(view.currentIndex !== row.index, "The click targets a different fit-result row");
            mouseClick(row, row.width / 2, row.height / 2);
            frame();
            compare(view.currentIndex, row.index, "Clicking a fit-result row makes that row current");
            compare(view.markerRow, row.index, "The current marker follows the clicked fit-result row");
            compare(currentChanges.count, 1, "The one click emits exactly one current-row change");
            compare(view.selectedIndexes.length, 0, "The marked fit-result row remains unselected");
        }
        compare(JSON.stringify(Probe.rows(view.model)), beforeRows, "Hover, selection and clicks preserve every displayed fit-result value");
        verify(dialog.opened, "Table pointer input does not dismiss or activate the fit-results dialog");
        capture(data.tag);
    }
}
