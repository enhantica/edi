// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import OnboardingAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "ExampleProjects.js" as Examples

TestCase {
    id: test
    name: "OnboardingExtraTables"
    when: windowShown
    property var app
    property var restoreWidths: []
    // The two saved LBCO aliases in the committed analysis.edi.
    readonly property var aliasSites: ["La", "Ba"]
    readonly property int aliasParameterColumn: 2
    FontMetrics {
        id: metrics
    }
    Text {
        id: displacementMeasure
        visible: false
        textFormat: Text.RichText
        text: "B<sub>iso</sub>"
    }
    Component {
        id: application
        Main {
            width: 1280
        }
    }
    function initTestCase() {
        Session.closeProject();
        app = application.createObject(null);
        verify(app !== null, "Extra-table acceptance uses the real app");
        compare(app.width, 1280, "The ordinary table case starts in an expanded laptop viewport");
        verify(Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The committed LBCO fixture supplies all table content");
        tryVerify(() => {
            for (let n = 0; n < 10 && app.pagesBuilt !== app.pagesWanted; ++n)
                OnboardingProbe.incubate(app);
            return app.pagesBuilt === app.pagesWanted;
        }, 5000, "All real workflow pages are ready for the live Extra-table census");
    }
    function cleanup() {
        for (const entry of restoreWidths)
            if (entry.table)
                entry.table.width = entry.width;
        restoreWidths = [];
    }
    function cleanupTestCase() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
    }
    function tables(pageIndex, inspect, tier = "extras", only = "") {
        if (pageIndex === AppState.Page.Structure)
            tryCompare(Session.project, "calculating", false, 15000, "LBCO derived structure content is ready before the Extra-table census");
        Ui.click(test, Probe, app, "appBar.tab." + ["home", "project", "structure", "experiment", "analysis", "report"][pageIndex]);
        Ui.waitForWorkflowPage(test, app);
        verify(waitForPolish(app), "The selected workflow page finishes layout before its sidebar tab is found");
        const page = Ui.page(app);
        const matches = Probe.objectsWithProperty(page, "objectName").filter(item => item.objectName === "sideBar.tab." + tier);
        const tab = matches.length === 1 ? matches[0] : null;
        verify(tab !== null, "The workflow page has the named sidebar tab to census: " + tier);
        if (!tab.enabled)
            return [];
        const pane = Ui.selectSidebarTab(test, page, tier, null, app);
        const groups = Render.descendants(pane).filter(item => item.objectName.startsWith("group.")
            && Ui.inPane(Ui.target(item)) && (!only || item.objectName === "group.expanded_atom_site"));
        // Reach Atoms in the cell before the other groups release its lazy content.
        groups.sort((a, b) => Number(b.objectName === "group.expanded_atom_site") - Number(a.objectName === "group.expanded_atom_site"));
        const found = [];
        for (const group of groups) {
            Ui.expandGroup(test, Probe, app, group.objectName);
            Ui.scrollIntoView(group.contentItem);
            tryVerify(() => {
                OnboardingProbe.incubate(app);
                const loaders = Probe.objectsWithProperty(group, "status").filter(item => OnboardingProbe.inheritsType(item, "QQuickLoader") && item.active);
                return loaders.every(item => item.status !== Loader.Loading);
            }, 5000, "On-screen groups finish loading their computed content before the table census");
            verify(waitForPolish(group), "An expanded group's lazy content finishes layout before its tables are enumerated");
            app.update();
            verify(waitForRendering(app.contentItem), "The expanded group is rendered before its live table census");
            for (const item of Render.descendants(group)) {
                if (typeof item.itemAtIndex !== "function" || item.columnWidths === undefined || found.includes(item.objectName))
                    continue;
                if (only && item.objectName !== only)
                    continue;
                Ui.scrollIntoView(item);
                item.forceLayout();
                tryVerify(() => item.headerItem !== null, 2000, "Each on-screen table creates its header before the live census measures it: " + item.objectName);
                // Computed content is released when another group becomes
                // active. Measure now, retaining only its stable name afterwards.
                found.push(item.objectName);
                inspect(item);
            }
        }
        return found;
    }
    function rowCells(table, index) {
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        tryVerify(() => table.itemAtIndex(index) !== null, 2000, "Every data row is materialised before its full cells are measured");
        return Render.cells(table.itemAtIndex(index));
    }
    function advance(text, font) {
        metrics.font = font;
        return metrics.advanceWidth(text);
    }
    function textRoom(label) {
        return label.width - (label.leftPadding || 0) - (label.rightPadding || 0);
    }
    function painted(label) {
        return label.visible && label.color.a > 0 && label.text !== "";
    }
    function natural(cell) {
        const labels = Render.descendants(cell).filter(item => typeof item.text === "string" && item.font && item.color !== undefined);
        let need = 0;
        for (const label of labels) {
            // A column header shows the widest of its registered forms that fits (ADR-0103, T9): that form stands whole.
            const full = typeof label.written === "string" ? label.written : typeof label.plainText === "string" && label.plainText !== "" ? label.plainText
                : typeof label.fullText === "string" ? label.fullText : label.text;
            const width = advance(full, label.font);
            need = Math.max(need, width);
            if (typeof label.longText === "string" && label.longText !== "" && advance(label.longText, label.font) + 1 <= textRoom(label))
                compare(full, label.longText, "A header with room for its long form shows that form");
            verify(label.truncated !== true && !/…|\.\.\./.test(label.text), "Every Extra-table header and cell shows its complete label without elision: " + full);
            verify(textRoom(label) + 1 >= width, "The full header or value fits its painted text viewport: " + full);
        }
        return need;
    }
    function middleKeepsTen(shown, full) {
        const ends = shown.split("…");
        return ends.length === 2 && ends.every(end => end !== "") &&
            full.startsWith(ends[0]) && full.endsWith(ends[1]) && ends[0].length + ends[1].length >= 10;
    }
    function aliasSelector(cell, row) {
        const site = aliasSites[row], full = `lbco.atom_site.${site}.adp_iso`;
        const picker = findChild(cell, "alias.parameter." + row);
        verify(picker && picker.visible && !picker.popup.visible, "The saved alias has a visible closed selector: " + full);
        compare(picker.displayText, full, "The closed selector retains the authored parameter name");
        compare(picker.ToolTip.text, full, "The tooltip gives the precise parameter name at either width");
        // The closed line excludes popup labels and unpainted editors.
        const names = Render.descendants(picker.contentItem).filter(item =>
            item.text === full && item.color !== undefined && painted(item));
        compare(names.length, 1, "The closed selector paints exactly one full-name segment");
        const name = names[0], arrow = picker.indicator;
        verify(arrow && painted(arrow), "The closed selector paints its drop-down arrow");

        const pieces = Array.from(name.parent.children).filter(item => typeof item.isIcon === "boolean");
        const icons = pieces.filter(piece => piece.isIcon);
        const text = pieces.filter(piece => !piece.isIcon);
        compare(text.map(piece => piece.text), [site, displacementMeasure.text, "·", full], "The LBCO aliases show the authored site, B with subscript iso and full name");
        const displacement = text[1];
        compare(displacement.textFormat, Text.RichText, "The displacement index renders as a subscript");
        displacementMeasure.font = displacement.font;
        compare(icons.length, 3, "The alias name carries its structure, atom site and displacement icons");
        verify(icons.every(icon => icon.text !== ""), "Each expected icon supplies a glyph for independent font measurement");
        const adornment = icons.reduce((width, icon) => width + advance(icon.text, icon.font), 0) +
            advance(site, text[0].font) + displacementMeasure.implicitWidth + advance("·", text[2].font) +
            (pieces.length - 1) * name.parent.spacing;
        const arrowWidth = advance(arrow.text, arrow.font);
        const margin = AppSizes.tableCellMargin;
        const insets = Math.max(picker.padding, margin) + margin + 2 * picker.padding + picker.spacing;
        // The combo box's right inset and closed line each reserve the arrow's advance.
        const chrome = adornment + insets + 2 * arrowWidth;
        const fullAdvance = advance(full, name.font);
        let minimumAdvance = 1;
        while (minimumAdvance < fullAdvance && !middleKeepsTen(metrics.elidedText(full, Text.ElideMiddle, minimumAdvance), full))
            ++minimumAdvance;
        verify(minimumAdvance < fullAdvance, "The fixture has a strictly narrower legal middle ellipsis");
        return {full, name, arrow, pieces, displacement, fullAdvance, minimumAdvance, fullWidth: chrome + fullAdvance, minimumWidth: chrome + minimumAdvance};
    }
    function checkAliasSelector(cell, selector, constrained) {
        const {full, name, arrow, pieces, displacement, fullAdvance, minimumAdvance, fullWidth, minimumWidth} = selector;
        const room = textRoom(name);
        const arrowLeft = arrow.mapToItem(cell, 0, 0).x;
        verify(arrowLeft >= 0 && arrow.mapToItem(cell, arrow.width, 0).x <= cell.width + 1,
            "The indicator stays inside the Parameter column: " + full);
        verify(name.mapToItem(cell, name.width, 0).x <= arrowLeft + 1,
            "The name's actual paint area ends before the arrow: " + full);
        verify(pieces.every(piece => painted(piece)), "The sized selector still paints its name and adornments: " + full);
        displacementMeasure.font = displacement.font;
        for (const piece of pieces.filter(piece => piece !== name)) {
            const needed = piece === displacement ? displacementMeasure.implicitWidth : advance(piece.text, piece.font);
            verify(!piece.truncated && textRoom(piece) + 1 >= needed &&
                piece.mapToItem(cell, piece.width, 0).x <= arrowLeft + 1,
                "Every closed-selector adornment fits before the arrow: " + full);
        }
        if (constrained) {
            verify(cell.width + 1 >= minimumWidth && cell.width + 1 < fullWidth && room + 1 >= minimumAdvance,
                "The constrained Parameter column retains the independent legal minimum: " + full);
            compare(name.elide, Text.ElideMiddle, "Only the constrained name elides in its middle");
            verify(name.truncated && name.clip, "The constrained name really elides and is clipped to its paint area");
            metrics.font = name.font;
            verify(middleKeepsTen(metrics.elidedText(full, Text.ElideMiddle, Math.floor(room)), full),
                "The real paint area keeps both ends and at least ten name characters: " + full);
        } else {
            verify(!name.truncated && cell.width + 1 >= fullWidth && room + 1 >= fullAdvance,
                "The ordinary Parameter column shows the whole independently measured name beside the adornments and arrow: " + full);
        }
    }
    function settledTable(table) {
        tryVerify(() => table.laidOut && table.drawn && !table.measureRunning && !table.refitting, 5000,
            "The live table has finished laying out its measured columns");
    }
    function test_every_extra_table_sizes_columns_from_content_data() {
        return ["structure", "project", "experiment", "analysis", "report"].map(page => ({
                    tag: page,
                    page: page
                }));
    }
    function test_every_extra_table_sizes_columns_from_content(data) {
        const pageIndex = {
            project: AppState.Page.Project,
            structure: AppState.Page.Structure,
            experiment: AppState.Page.Experiment,
            analysis: AppState.Page.Analysis,
            report: AppState.Page.Report
        }[data.page];
        function inspect(table) {
            Ui.scrollIntoView(table);
            verify(waitForPolish(table), "Ordinary-width Extra tables finish layout before column measurements");
            const aliases = data.page === "analysis" && table.objectName === "aliases.list";
            settledTable(table);
            if (aliases) {
                compare(table.count, aliasSites.length, "The committed LBCO table draws both saved alias rows");
            }
            const headers = Render.cells(table.headerItem), needs = headers.map(cell => natural(cell));
            verify(headers.length > 0, "Each live table exposes real header cells for independent font measurement");
            let cells = headers;
            for (let row = 0; row < table.count; ++row) {
                rowCells(table, row);
                const delegate = table.itemAtIndex(row);
                verify(delegate.styledCells !== null, "The displayed row owns the full set of actual cells");
                cells = Array.from(delegate.styledCells.children);
                for (let column = 0; column < cells.length; ++column) {
                    const cell = cells[column];
                    if (aliases && column === aliasParameterColumn) {
                        const selector = aliasSelector(cell, row);
                        checkAliasSelector(cell, selector, false);
                        needs[column] = Math.max(needs[column], selector.fullWidth);
                    } else {
                        needs[column] = Math.max(needs[column] || 0, natural(cell));
                    }
                }
            }
            const widths = cells.map(cell => cell.width);
            for (let column = 0; column < widths.length; ++column)
                verify(widths[column] + 1 >= (needs[column] || 0), "Each column fits the larger of its independently measured header and widest cell: " + table.objectName + ":" + column);
            // ADR-0103 T4 puts spare room immediately before the trailing controls.
            const kinds = table.columnKinds;
            const filler = aliases ? aliasParameterColumn : kinds.length > 0
                ? kinds.reduce((last, kind, column) => kind === "control" || kind === "mark" || kind === "index" ? last : column, -1)
                : table.columns.lastIndexOf(-1);
            verify(filler >= 0, "The Extra table has a data column before its trailing controls");
            compare(table.fillerIndex, filler, "The filler follows the ADR-0103 column order");
            const original = table.width;
            restoreWidths.push({
                table: table,
                width: original
            });
            table.width = original + 120;
            verify(waitForPolish(table), "The spare-width witness applies a wider available table viewport");
            verify(waitForRendering(app.contentItem), "The widened table paints the new column geometry");
            let after;
            if (table.count) {
                rowCells(table, table.count - 1);
                after = Array.from(table.itemAtIndex(table.count - 1).styledCells.children);
            } else {
                after = Render.cells(table.headerItem);
            }
            compare(after.length, widths.length, "The same full set of live columns is measured at both widths");
            for (let column = 0; column < widths.length; ++column)
                fuzzyCompare(after[column].width - widths[column], column === filler ? 120 : 0, 1, "All spare width goes to the filler, never to the widest content columns");
            if (aliases) {
                settledTable(table);
                for (let row = 0; row < table.count; ++row) {
                    const cell = rowCells(table, row)[aliasParameterColumn];
                    checkAliasSelector(cell, aliasSelector(cell, row), false);
                }
            }
            table.width = original;
        }
        const found = tables(pageIndex, inspect);
        if (data.page === "analysis")
            verify(found.includes("aliases.list") && found.includes("constraints.list"),
                "The Analysis census reaches the actual saved alias and constraint tables");
    }
    function test_parameter_alias_elides_at_a_constrained_width() {
        const found = tables(AppState.Page.Analysis, table => {
            if (table.objectName !== "aliases.list")
                return;
            settledTable(table);
            compare(table.count, aliasSites.length, "The constrained viewport uses both saved LBCO aliases");
            const headers = Render.cells(table.headerItem);
            compare(headers.length, 4, "The alias table has its row number, ID, Parameter and remove control");
            let idWidth = natural(headers[1]);
            const required = aliasSites.map((site, row) => {
                const cells = rowCells(table, row);
                const selector = aliasSelector(cells[aliasParameterColumn], row);
                idWidth = Math.max(idWidth, advance("biso_" + site, selector.name.font));
                return selector;
            });
            const minimum = Math.max(natural(headers[aliasParameterColumn]), ...required.map(selector => selector.minimumWidth));
            const whole = Math.min(...required.map(selector => selector.fullWidth));
            verify(whole > minimum + 2, "The authored names have a useful constrained range above the legal minimum");
            const fixed = table.columns[0] + table.columns[3] + 3 * table.columnSpacing + 2 * table.rowPadding;
            const constrainedWidth = Math.ceil(fixed + idWidth + 2 * AppSizes.tableCellMargin + (minimum + whole) / 2);
            verify(constrainedWidth < table.width, "The separately authored viewport is narrower than the normal table");
            restoreWidths.push({table: table, width: table.width});
            table.width = constrainedWidth;
            verify(waitForPolish(table), "The explicit constrained viewport polishes before reading its labels");
            settledTable(table);
            for (const header of Render.cells(table.headerItem))
                natural(header);
            for (let row = 0; row < table.count; ++row) {
                const cells = rowCells(table, row);
                compare(cells.length, 4, "The constrained alias table keeps every column");
                natural(cells[1]);
                const remove = cells[3];
                verify(remove.visible && remove.mapToItem(table, remove.width, 0).x <= table.width + 1,
                    "The remove control stays within the constrained table");
                const cell = cells[aliasParameterColumn];
                const selector = aliasSelector(cell, row);
                checkAliasSelector(cell, selector, true);
                const picker = findChild(cell, "alias.parameter." + row);
                picker.popup.open();
                tryVerify(() => picker.popup.opened && picker.searchField !== null, 2000,
                          "The narrowed alias can open its searchable list");
                picker.searchField.text = aliasSites[row];
                tryCompare(picker, "searchText", aliasSites[row], 2000,
                           "The open list searches for the independently named site");
                picker.popup.close();
                tryVerify(() => !picker.popup.visible && picker.searchText === "", 2000,
                          "Closing an alias list clears its search before it can affect later options");
                compare(picker.displayText, `lbco.atom_site.${aliasSites[row]}.adp_iso`,
                        "Opening, searching and closing keep the chosen alias parameter");
            }
        });
        verify(found.includes("aliases.list"), "The constrained viewport is applied to the real Analysis alias table");
    }
    function test_numeric_cells_follow_atom_sites_and_cartesian_zero() {
        let numbers = 0, cartesianZeros = 0;
        function inspect(table) {
            settledTable(table);
            for (let row = 0; row < table.count; ++row) {
                for (const root of rowCells(table, row)) {
                    for (const cell of Render.descendants(root)) {
                        // Generated Cartesian coordinates are read-only file tokens on Info.
                        if (table.objectName === "generated.expanded_atom_site.list"
                            && /(?:^|\.)cartn_[xyz](?:\.|$)/i.test(cell.objectName)
                            && typeof cell.text === "string" && String(cell.value).trim() !== ""
                            && Math.abs(Number(cell.value)) < 1e-10) {
                            ++cartesianZeros;
                            compare(cell.text, "0", "Cartesian values within the independent 1e-10 zero tolerance display as 0");
                        }
                        if (typeof cell.value !== "number" || typeof cell.text !== "string" || !isFinite(cell.value))
                            continue;
                        ++numbers;
                        // ADR-0029 uses the Atom sites formatter as the reference for Extra tables.
                        const reference = NumberText.parameter(cell.value, 0, 6);
                        if (!/[eE][+-]?\d/.test(reference))
                            verify(!/[eE][+-]?\d/.test(cell.text), "An Extra-table value stays fixed when the Atom sites formatter uses fixed notation");

                    }
                }
            }
        }
        tables(AppState.Page.Structure, inspect);
        verify(numbers > 0, "LBCO exercises numeric Extra cells");
        const found = tables(AppState.Page.Structure, inspect, "info", "generated.expanded_atom_site.list");
        verify(found.includes("generated.expanded_atom_site.list"),
               "The numeric witness actually reaches Atoms in the cell");
        verify(numbers > 0 && cartesianZeros > 0, "LBCO exercises numeric Extra cells and near-zero Cartesian coordinates: numbers=" + numbers + " zeros=" + cartesianZeros);
    }
    function test_scattering_lengths_explains_standard_values_without_overrides() {
        // The saved LBCO example declares no custom overrides. Standard element
        // values must not be materialised as rows in this category.
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.click(test, Probe, app, "sideBar.tab.extras");
        const group = Ui.find(Ui.page(app), "group.scattering_length", true);
        verify(group !== null, "LBCO exposes its custom scattering-length overrides group");
        Ui.expandGroup(test, Probe, app, group.objectName);
        verify(waitForPolish(group), "The expanded overrides group finishes laying out its empty state");
        const lists = Render.descendants(group).filter(item => typeof item.itemAtIndex === "function" && item.count !== undefined);
        for (const list of lists)
            compare(list.count, 0, "A standard-values LBCO project has no custom scattering-length rows");
        const expected = "No custom scattering lengths: the standard values are used.";
        const labels = Render.texts(group).filter(item => item.text === expected);
        compare(labels.length, 1, "The empty custom-overrides group explains standard values with the exact agreed text");
        Ui.scrollIntoView(labels[0]);
        verify(waitForRendering(labels[0]) && Ui.rendered(labels[0]), "The expanded group's standard-values explanation is visibly rendered");
    }
}
