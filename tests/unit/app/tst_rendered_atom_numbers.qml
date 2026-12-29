// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ProjectTextAcceptance 1.0
import ReportAcceptance 1.0
import "NumericCellInk.js" as Ink
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "RenderedAtomNumbers"
    when: windowShown
    property var appWindow

    Component {
        id: application
        Main {}
    }

    ProjectTextProof { id: proof }
    TextMetrics { id: inkMetrics }
    SignalSpy { id: frames; target: appWindow; signalName: "frameSwapped" }
    Component {
        id: signedZeroCell
        TextCell {
            accepts: "number"
            uid: "expanded_atom_site.cartn_x"
            value: Number("-0")
            displayed: true
            readOnly: true
        }
    }

    function cleanup() {
        Session.closeProject();
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
    }

    // Read the displayed precision without using the application's formatter.
    function roundedAsShown(raw, shown) {
        const superscripts = "⁰¹²³⁴⁵⁶⁷⁸⁹";
        const text = shown.trim().replace(/−/g, "-")
            .replace(/×10(⁻?)([⁰¹²³⁴⁵⁶⁷⁸⁹]+)$/, (all, sign, power) =>
                "e" + (sign ? "-" : "") + Array.from(power, digit => superscripts.indexOf(digit)).join(""));
        const match = /^([+-]?\d+)(?:\.(\d+))?(?:[eE]([+-]?\d+))?$/.exec(text);
        if (!match)
            return false;
        const place = Math.pow(10, Number(match[3] ?? 0) - (match[2] ?? "").length);
        const actual = Number(text);
        const error = Math.abs(raw - actual);
        const floatingNoise = Number.EPSILON * 8 * Math.max(Math.abs(raw), Math.abs(actual), place);
        return error <= place / 2 + floatingNoise;
    }

    function inkProblems(cell, context, viewport = null) {
        inkMetrics.font = cell.font;
        inkMetrics.text = cell.text;
        const issues = Ink.problems(cell, cell.text, context, viewport);
        if (inkMetrics.advanceWidth > cell.width + 0.5)
            issues.push(context + ": " + cell.text + " needs " + inkMetrics.advanceWidth + " px in " + cell.width + " px");
        return issues;
    }

    function inspectRows(table, context) {
        let numbers = 0, zeros = 0, zeroCuts = 0, otherCuts = 0, scientific = 0, cellCuts = 0;
        const faults = [];
        const numericColumns = [];
        for (let column = 1; column < table.columnKinds.length; ++column)
            if (["number", "displacement", "bracketed"].includes(table.columnKinds[column]))
                numericColumns.push(column - 1);
        verify(numericColumns.length > 0, "The calculated table declares its numeric kinds");
        for (let index = 0; index < table.count; ++index) {
            let row = table.itemAtIndex(index);
            if (!Ui.exposed(row)) {
                table.positionViewAtIndex(index, ListView.Contain);
                tryVerify(() => !table.moving && Ui.exposed(table.itemAtIndex(index)), 4000,
                          "The calculated row is actually exposed at " + context + ", row " + index);
                row = table.itemAtIndex(index);
            }
            const numeric = Render.descendants(row).filter(cell =>
                cell.modelData && typeof cell.token === "string" && numericColumns.includes(cell.modelData.column));
            compare(numeric.length, numericColumns.length, "Every declared numeric column has its own rendered cell");
            for (const cell of numeric) {
                if (cell.token.trim() === "" || !isFinite(Number(cell.token)))
                    continue;
                // The raw token comes from the calculated model, before any presentation conversion.
                const value = Number(cell.token);
                const where = context + " " + cell.objectName;
                const ink = inkProblems(cell, where, table);
                const room = cell.width - cell.leftPadding - cell.rightPadding;
                if (inkMetrics.advanceWidth > room + 0.5 && !ink.length)
                    ink.push(where + ": " + cell.text + " exceeds the room between the cell margins");
                if (ink.some(problem => !problem.endsWith("against a viewport")))
                    ++cellCuts;
                if (!roundedAsShown(value, cell.text))
                    faults.push(where + ": model " + cell.token + ", rendered " + cell.text);
                if (cell.text.includes("×10"))
                    ++scientific;
                if (value === 0) {
                    ++zeros;
                    zeroCuts += Number(ink.length > 0);
                    if (cell.text.startsWith("-") || cell.text.startsWith("−"))
                        faults.push(where + ": zero carries a negative sign: " + cell.text);
                } else {
                    otherCuts += Number(ink.length > 0);
                }
                if (cell.modelData.name === "u_iso" && index === 0
                    && table.columnKinds[cell.modelData.column + 1] !== "displacement")
                    faults.push(where + ": Uiso does not declare the displacement kind");
                faults.push(...ink);
                ++numbers;
            }
        }
        console.info("CALCULATED-CELLS", context, "rows", table.count, "numbers", numbers,
                     "zeros", zeros, "zero cuts", zeroCuts, "other cuts", otherCuts,
                     "scientific", scientific, "faults", faults.length, "inside-cell cuts", cellCuts);
        verify(numbers > 0 && zeros > 0, "The measurement reaches calculated values and real zeros at " + context);
        return faults;
    }

    function observeFrame(context) {
        verify(waitForPolish(appWindow.contentItem), context + ": pending layout has been polished");
        const before = frames.count;
        appWindow.update();
        tryVerify(() => frames.count > before, 10000, context + ": the window rendered a requested frame");
    }

    function leftInTable(cell, table) {
        return cell.mapToItem(table, 0, 0).x;
    }

    function checkColumnGeometry(headings, cells, kinds, table, context, faults) {
        const widths = new Map();
        for (let column = 0; column < kinds.length; ++column) {
            const heading = headings[column];
            const cell = cells[column];
            const kind = kinds[column];
            if (Math.abs(leftInTable(heading, table) - leftInTable(cell, table)) > 1 ||
                Math.abs(heading.width - cell.width) > 1)
                faults.push(context + ": title and body differ for column " + column);
            // A name keeps its own text width under T5. Equal widths apply to the numeric kinds.
            if (!["number", "displacement", "bracketed", "value"].includes(kind))
                continue;
            // T4 puts any spare space in the final data column's right padding.
            const coreWidth = cell.width - (column === table.fillerIndex ? table.fillerWidth : 0);
            if (widths.has(kind) && Math.abs(widths.get(kind) - coreWidth) > 1)
                faults.push(context + ": " + kind + " columns differ in core width, " +
                            widths.get(kind) + " and " + coreWidth + " px at column " + column);
            if (!widths.has(kind))
                widths.set(kind, coreWidth);
        }
    }

    function thumbOnScreen(bar) {
        const thumb = bar?.contentItem;
        return thumb && thumb.opacity > 0.05 && bar.opacity > 0.05 && Ui.exposed(thumb);
    }

    function scrollBarTo(bar, table, fraction, context) {
        const range = table.contentWidth - table.width;
        const initial = table.contentX - table.originX;
        const delta = fraction * range - initial;
        if (Math.abs(delta) <= 2)
            return;
        const thumb = bar.contentItem;
        const center = thumb.mapToItem(bar, thumb.width / 2, thumb.height / 2);
        const travel = bar.availableWidth - thumb.width;
        verify(travel > 0, context + ": the visible horizontal thumb has room to drag");
        const dx = Math.round(delta * travel / range);
        mousePress(bar, center.x, center.y, Qt.LeftButton);
        mouseMove(bar, center.x + dx, center.y);
        mouseRelease(bar, center.x + dx, center.y, Qt.LeftButton);
        tryVerify(() => !table.moving && Math.abs(table.contentX - table.originX - fraction * range) < 4,
                  4000, context + ": moving the real scrollbar reaches " + fraction + " of the row");
    }

    function checkScrollbarStrip(table, bar, context, faults) {
        const strip = Ui.find(table, "table.barStrip");
        const barTop = bar.mapToItem(table, 0, 0).y;
        let stripTop = barTop;
        if (strip) {
            stripTop = strip.mapToItem(table, 0, 0).y;
            const stripLeft = strip.mapToItem(table, 0, 0).x;
            if (strip.height < bar.height - 0.5 || Math.abs(stripTop + strip.height - table.height) > 0.5 ||
                Math.abs(stripLeft) > 0.5 || strip.width < table.width - 0.5 || table.bottomMargin < strip.height - 0.5 ||
                strip.opacity < 0.99 || strip.color.a < 0.99 || bar.z <= strip.z || barTop < stripTop - 0.5)
                faults.push(context + ": the horizontal bar does not occupy a reserved strip across the table bottom");
        } else {
            faults.push(context + ": the horizontal scrollbar has no separate visible strip");
        }
        table.positionViewAtEnd();
        // The ListView shortcut stops before its bottom margin. Use the actual wheel for that last reach.
        if (!table.atYEnd) {
            const hit = Ui.clickPoint(table);
            verify(hit !== null, context + ": the vertical wheel has a visible target inside the table");
            mouseWheel(table, hit.x, hit.y, 0, -1200);
        }
        let last;
        tryVerify(() => {
            last = table.itemAtIndex(table.count - 1);
            return table.atYEnd && !table.moving && Ui.exposed(last);
        }, 4000, context + ": the last data row can be brought into view above the bar");
        observeFrame(context + ", with the last row in view");
        const bottom = last.mapToItem(table, 0, last.height).y;
        if (stripTop < bottom - 0.5)
            faults.push(context + ": the horizontal scrollbar strip overlaps the last row by " + (bottom - stripTop) + " px");
        console.info("ATOM-STRIP", context, "last row ends", bottom, "strip begins", stripTop, "bar begins", barTop);
        table.positionViewAtBeginning();
    }

    function inspectScroll(table, width, minimumFitWidth, context, faults) {
        table.positionViewAtBeginning();
        let headings, cells;
        tryVerify(() => {
            headings = Render.cells(table.headerItem);
            cells = Render.cells(table.itemAtIndex(0));
            return headings.length === table.columnKinds.length && cells.length === headings.length;
        }, 4000, context + ": every declared column has an aligned title and body cell");
        checkColumnGeometry(headings, cells, table.columnKinds, table, context, faults);
        const widths = cells.map(cell => cell.width).filter(width => width > 0.5);
        const rowWidth = widths.reduce((total, width) => total + width, 0) +
                         table.columnSpacing * (widths.length - 1) + 2 * table.rowPadding;
        const overflows = rowWidth > table.width + 0.5;
        const bar = table.ScrollBar.horizontal;
        console.info("ATOM-LAYOUT", context, "room", table.width, "rows", rowWidth,
                     "scroll", overflows, "widths", JSON.stringify(cells.map(cell => cell.width)),
                     "numeric floors", JSON.stringify(table.numberNeeds));
        if (overflows && width >= minimumFitWidth)
            faults.push(context + ": the calculated columns must fit at this example's desktop width");
        if (!overflows) {
            if (thumbOnScreen(bar) || Math.abs(table.contentX - table.originX) > 1)
                faults.push(context + ": a table that fits retains a visible bar or a sideways offset");
            if (table.contentWidth > table.width + 1)
                faults.push(context + ": the table scrolls farther than its columns require");
            return false;
        }
        if (!(bar && bar.policy === ScrollBar.AlwaysOn && bar.interactive)) {
            faults.push(context + ": wider columns have no visible, interactive horizontal bar at rest");
            return false;
        }

        if (Math.abs(table.contentWidth - rowWidth) > 1)
            faults.push(context + ": the scrollbar extends past the last column");
        Ui.scrollIntoView(bar);
        mouseMove(appWindow.contentItem, 4, 4);
        tryVerify(() => !table.moving && thumbOnScreen(bar), 5000,
                  context + ": the horizontal thumb is in view while the pointer is elsewhere");
        checkScrollbarStrip(table, bar, context, faults);
        tryVerify(() => {
            cells = Render.cells(table.itemAtIndex(0));
            return cells.length === headings.length;
        }, 4000, context + ": the first data row returns for the horizontal sweep");
        const pinned = [cells[0], cells[1], headings[0], headings[1]];
        const initial = pinned.map(cell => leftInTable(cell, table));
        const reached = new Set();
        let partialNumbers = 0;
        const fixed = Math.max(2, table.pinnedColumns);
        for (const fraction of [0, 0.25, 0.5, 0.75, 1]) {
            scrollBarTo(bar, table, fraction, context);
            observeFrame(context + ", after dragging the scrollbar");
            checkColumnGeometry(headings, cells, table.columnKinds, table, context, faults);
            const pinEdge = leftInTable(cells[fixed - 1], table) + cells[fixed - 1].width;
            for (let index = 0; index < pinned.length; ++index) {
                if (Math.abs(leftInTable(pinned[index], table) - initial[index]) > 1 ||
                    pinned[index].opacity < 0.9 || !Ui.exposed(pinned[index]))
                    faults.push(context + ": row number or first column moved or disappeared while scrolling");
            }
            for (let column = 0; column < headings.length; ++column) {
                const cell = cells[column];
                const left = leftInTable(cell, table);
                const right = left + cell.width;
                const clipLeft = column < fixed ? 0 : pinEdge;
                const clipRight = table.width;
                const fits = left >= clipLeft - 0.5 && right <= clipRight + 0.5;
                const intersects = right > clipLeft + 0.5 && left < clipRight - 0.5;
                const numeric = ["number", "displacement", "bracketed"].includes(table.columnKinds[column]) &&
                                typeof cell.token === "string" && cell.token.trim() !== "" && isFinite(Number(cell.token));
                if (!fits && intersects && numeric) {
                    ++partialNumbers;
                    if (cell.visible && cell.opacity > 0.01 && cell.color.a > 0.01)
                        faults.push(context + ": partially visible " + cell.objectName + " still paints " + cell.text);
                }
                if (fits && Ui.exposed(cell) && Ui.exposed(headings[column]) &&
                    cell.opacity > 0.9 && headings[column].opacity > 0.9) {
                    reached.add(column);
                    if (numeric)
                        faults.push(...inkProblems(cell, context + " exposed " + cell.objectName, table));
                }
            }
        }
        if (reached.size !== headings.length)
            faults.push(context + ": the real scrollbar exposed only " + reached.size + " of " + headings.length + " columns");
        if (width === 360 && partialNumbers === 0)
            faults.push(context + ": the sweep must witness a partly visible numeric cell");
        mouseMove(appWindow.contentItem, 4, 4);
        tryVerify(() => !table.moving && !bar.pressed && thumbOnScreen(bar), 4000,
                  context + ": the horizontal thumb stays visible after the drag and pointer leave");
        console.info("ATOM-SCROLL", context, "reached", reached.size, "of", headings.length, "partial numbers", partialNumbers);
        return true;
    }

    function openWindow(path) {
        verify(Session.openProject(path), "The declared reference project opens in the real application: " + Session.lastError);
        appWindow = application.createObject(null, {width: 1480, height: 1000, visible: true});
        verify(appWindow !== null, "The real window is present for the calculated-number check");
    }

    function checkResultAndSignedZero() {
        const path = SettingsProof.copyProject(proof.project());
        const file = "analysis/analysis.edi";
        const result = "\n_fit_result.result_kind deterministic\n_fit_result.success true\nloop_\n"
            + "_fit_result_bank.experiment_id\n_fit_result_bank.n_data_points\n"
            + "_fit_result_bank.prof_wr_factor\n_fit_result_bank.prof_r_factor\nexperiment 137 0 0.125\n";
        verify(SettingsProof.write(path, file, SettingsProof.text(path, file) + result),
               "The fixture copy contains authored zero and nonzero R factors and a count");
        openWindow(path);
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "sideBar.tab.info");
        appWindow.width = 1480;
        tryCompare(AppSizes, "appWidth", 1480, 4000, "The bank result is read with room for its declared format");
        let group;
        tryVerify(() => (group = Ui.find(Ui.page(appWindow), "group.fit_result_bank", true)) !== null,
                  4000, "Analysis Info shows the generated bank result");
        if (group.collapsed)
            Ui.click(test, Probe, appWindow, "group.fit_result_bank");
        Ui.scrollIntoView(group);
        const facts = [["prof_wr_factor", "0.00", "%"], ["prof_r_factor", "12.50", "%"], ["n_data_points", "137", ""]];
        const faults = [];
        for (const [name, expected, unit] of facts) {
            let cell;
            tryVerify(() => (cell = Ui.find(group, "generated.fit_result_bank." + name + ".0")) !== null,
                      4000, "The authored bank row exposes " + name);
            const table = Ui.find(group, "generated.fit_result_bank.list");
            const heading = Render.descendants(table.headerItem).find(item =>
                item.index === cell.modelData.column && typeof item.units === "string");
            verify(heading !== undefined, "Each bank value has its own rendered column header");
            if (cell.text !== expected || heading.units !== unit)
                faults.push(name + ": rendered " + cell.text + " [" + heading.units + "], expected " + expected + " [" + unit + "]");
            faults.push(...inkProblems(cell, "bank " + name));
            console.info("BANK-NUMBER", name, cell.text, "header unit", heading.units);
        }

        const signed = signedZeroCell.createObject(appWindow.contentItem, {x: 25, y: 120, width: 120, height: 32});
        verify(signed !== null && 1 / signed.value === -Infinity, "The production numeric cell receives IEEE negative zero");
        tryCompare(signed, "text", "0.0000", 4000, "With room the signed zero keeps its full unsigned display");
        inkMetrics.font = signed.font;
        for (const expected of ["0.00", "0"]) {
            inkMetrics.text = expected;
            signed.width = Math.ceil(inkMetrics.advanceWidth + signed.leftPadding + signed.rightPadding + 1);
            verify(waitForPolish(appWindow.contentItem) && waitForRendering(appWindow.contentItem),
                   "The signed-zero width is observed after a rendered frame");
            if (signed.text !== expected)
                faults.push("signed zero in " + signed.width + " px: " + signed.text + " instead of " + expected);
            faults.push(...inkProblems(signed, "signed zero with room for " + expected));
            console.info("SIGNED-ZERO", signed.text, "expected", expected, "column px", signed.width);
        }

        signed.value = -3.14e-12;
        inkMetrics.text = "-3.1×10⁻¹²";
        signed.width = Math.ceil(inkMetrics.advanceWidth + signed.leftPadding + signed.rightPadding + 2);
        verify(waitForPolish(appWindow.contentItem) && waitForRendering(appWindow.contentItem),
               "The tiny nonzero is read from the rendered scientific cell");
        if (!signed.text.includes("×10") || !roundedAsShown(signed.value, signed.text))
            faults.push("the tiny authored " + signed.value + " has incorrect scientific ink " + signed.text);
        faults.push(...inkProblems(signed, "tiny signed scientific number"));
        console.info("SCIENTIFIC-NUMBER", signed.value, signed.text, "column px", signed.width);
        return faults;
    }

    function test_expanded_atom_rows_keep_their_rendered_numbers_data() {
        return [
            {tag: "LBCO HRPT", project: "pd-neut-cwl_lbco-hrpt", minimumFitWidth: 913},
            {tag: "CoSiO D20 2 K", project: "pd-neut-cwl_cosio-d20_2k", minimumFitWidth: 913},
            {tag: "Y2O3 SPODI", project: "pd-neut-cwl_y2o3-spodi", minimumFitWidth: 1024},
            {tag: "YAP SPODI 3 K", project: "pd-neut-cwl_yap-spodi_3k", minimumFitWidth: 1140, requireScroll: true}
        ];
    }

    function test_expanded_atom_rows_keep_their_rendered_numbers(data) {
        let faults = [];
        openWindow(Probe.repoUrl("docs/user/cli/" + data.project + "/project"));
        Ui.click(test, Probe, appWindow, "appBar.tab.structure");
        Ui.click(test, Probe, appWindow, "sideBar.tab.info");
        let group;
        tryVerify(() => (group = Ui.find(Ui.page(appWindow), "group.expanded_atom_site", true)) !== null,
                  4000, "Structure Info shows the actual Atoms in the cell group");
        if (group.collapsed)
            Ui.click(test, Probe, appWindow, "group.expanded_atom_site");
        Ui.scrollIntoView(group);
        let table;
        tryVerify(() => {
            table = Ui.find(group, "generated.expanded_atom_site.list");
            return table !== null && table.count > 0;
        }, 12000, "The generated atom table is populated with calculated rows");
        if (data.project === "pd-neut-cwl_y2o3-spodi")
            verify(table.count >= 48, "The large structure spans multiple virtualized views of calculated rows");
        let returningWide = false;
        for (const width of [1480, 1180, 1140, 1024, 913, 360, 1480]) {
            appWindow.width = width;
            tryCompare(AppSizes, "appWidth", width, 4000, "The actual layout reads the requested width");
            tryVerify(() => !Ui.moving(Ui.page(appWindow)) && !table.moving,
                      4000, "The generated table settles before rendered numbers are read");
            const context = data.project + " at " + width + " px" + (returningWide ? " after widening" : "");
            observeFrame(context);
            if (!returningWide)
                faults = faults.concat(inspectRows(table, context));
            const scrolled = inspectScroll(table, width, data.minimumFitWidth, context, faults);
            if (width === 360 && data.requireScroll && !scrolled)
                faults.push(context + ": the compact YAP table must exercise a working scrollbar");
            returningWide = width === 360;
        }
        compare(faults.length, 0,
                "Calculated numbers fit whole, keep their shown precision and remain reachable: "
                + faults.slice(0, 12).join("; "));
    }

    function test_result_percent_count_signed_and_scientific_values_fit() {
        const faults = checkResultAndSignedZero();
        compare(faults.length, 0, "The bank result and numeric controls fit as rendered: " + faults.join("; "));
    }
}
