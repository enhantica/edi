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

    function inkProblems(cell, context) {
        inkMetrics.font = cell.font;
        inkMetrics.text = cell.text;
        const issues = Ink.problems(cell, cell.text, context);
        if (inkMetrics.advanceWidth > cell.width + 0.5)
            issues.push(context + ": " + cell.text + " needs " + inkMetrics.advanceWidth + " px in " + cell.width + " px");
        return issues;
    }

    function inspectRows(table, context) {
        let numbers = 0, zeros = 0, zeroCuts = 0, otherCuts = 0, scientific = 0;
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
                const ink = inkProblems(cell, where);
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
                     "scientific", scientific, "faults", faults.length);
        verify(numbers > 0 && zeros > 0, "The measurement reaches calculated values and real zeros at " + context);
        return faults;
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

    function test_expanded_atom_rows_keep_their_rendered_numbers() {
        let faults = [];
        for (const project of ["pd-neut-cwl_lbco-hrpt", "pd-neut-cwl_cosio-d20_2k",
                               "pd-neut-cwl_y2o3-spodi"]) {
            openWindow(Probe.repoUrl("docs/user/cli/" + project + "/project"));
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
            if (project === "pd-neut-cwl_y2o3-spodi")
                verify(table.count >= 48, "The large structure spans multiple virtualized views of calculated rows");
            for (const width of [1480, 1140, 1024, 913]) {
                appWindow.width = width;
                tryCompare(AppSizes, "appWidth", width, 4000, "The actual layout reads the requested width");
                tryVerify(() => !Ui.moving(Ui.page(appWindow)) && !table.moving,
                          4000, "The generated table settles before rendered numbers are read");
                verify(waitForPolish(appWindow.contentItem) && waitForRendering(appWindow.contentItem),
                       "The width is observed after a production frame");
                faults = faults.concat(inspectRows(table, project + " at " + width + " px"));
            }
            cleanup();
        }
        faults = faults.concat(checkResultAndSignedZero());
        compare(faults.length, 0,
                "Calculated numbers and zeros fit whole and displayed values agree at their shown precision: "
                + faults.slice(0, 12).join("; "));
    }
}
