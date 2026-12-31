// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as EaStyle
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EdiTableWork 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

Item {
    id: surface
    width: 1200
    height: 900

    SwipeView {
        id: pages
        anchors.fill: parent
        interactive: false
        Item { id: page }
        Item {}
    }
    Component {
        id: atoms
        AtomSitesGroup {}
    }
    Component {
        id: datasets
        DatasetsGroup { collapsed: false }
    }
    Component {
        id: measured
        MeasuredRangeGroup {}
    }
    Component {
        id: parameters
        ParametersGroup {}
    }
    FontMetrics { id: metrics }

    TestCase {
        id: test
        name: "TableWork"
        when: windowShown
        readonly property int visibleRows: 10
        readonly property string scanFixture: "tests/fixtures/correlations/scan-sequential"
        property var settings

        function init() {
            settings = [Preferences.analysisShowNotMeasured, Preferences.analysisShowBySymmetry,
                Preferences.analysisShowByConstraint, Preferences.analysisShowFixedSettings];
            Preferences.analysisShowNotMeasured = true;
            Preferences.analysisShowBySymmetry = true;
            Preferences.analysisShowByConstraint = true;
            Preferences.analysisShowFixedSettings = true;
            pages.currentIndex = 0;
        }
        function cleanup() {
            Session.closeProject();
            Preferences.analysisShowNotMeasured = settings[0];
            Preferences.analysisShowBySymmetry = settings[1];
            Preferences.analysisShowByConstraint = settings[2];
            Preferences.analysisShowFixedSettings = settings[3];
        }

        function openProject(kind, count) {
            let location;
            if (kind === "atoms") {
                location = SettingsProof.copyProject(Probe.repoUrl("docs/user/cli/pd-neut-cwl_lbco-hrpt/project"));
                const file = "structures/lbco.edi";
                // Six sites per conventional cell, all explicit in P1. Only one occupancy needs all six digits.
                const repeat = count === 600 ? [5, 5, 4] : [4, 5, 1];
                let header = SettingsProof.text(location, file).split("loop_")[0].replace('"P m -3 m"', '"P 1"');
                for (const [index, axis] of ["a", "b", "c"].entries())
                    header = header.replace(new RegExp("_cell.length_" + axis + " [^\n]+"), "_cell.length_" + axis + " " + 3.88 * repeat[index]);
                const fields = ["id", "type_symbol", "fract_x", "fract_y", "fract_z",
                    "wyckoff_letter", "occupancy", "adp_iso", "adp_type"];
                const rows = [];
                const basis = [["La", 0, 0, 0, 0.5], ["Ba", 0, 0, 0, 0.5], ["Co", 0.5, 0.5, 0.5, 1],
                    ["O", 0, 0.5, 0.5, 1], ["Ob", 0.5, 0, 0.5, 1], ["Oc", 0.5, 0.5, 0, 1]];
                const [a, b, c] = repeat;
                for (let i = 0; i < a; ++i)
                    for (let j = 0; j < b; ++j)
                        for (let k = 0; k < c; ++k)
                            for (const [label, x, y, z, occupancy] of basis) {
                                const id = i === 0 && j === 0 && k === 0 ? label : `${label}_${i}_${j}_${k}`;
                                rows.push([id, label.startsWith("O") ? "O" : label,
                                    (x + i) / a, (y + j) / b, (z + k) / c, "a",
                                    rows.length === count / 2 ? "0.123456" : occupancy, 0.5, "Biso"].join(" "));
                            }
                verify(SettingsProof.write(location, file, header + "\nloop_\n" +
                    fields.map(field => "_atom_site." + field).join("\n") + "\n" + rows.join("\n") + "\n"),
                    "The conventional example cell is expanded by six authored sites per repeat");
            } else if (kind === "parameters") {
                location = Probe.repoUrl("docs/user/cli/sc-neut-cwl_cosio-heidi/project");
            } else {
                location = SettingsProof.copyProject(Probe.repoUrl(scanFixture));
                if (kind === "measured") {
                    const rows = Array.from({length: count}, (_, row) => {
                        const x = row === 156 ? "46.240012345" : (40 + 0.04 * row).toFixed(2);
                        return x + " 12.5 1";
                    }).join("\n") + "\n";
                    for (const file of ["01.xy", "02.xy"])
                        verify(SettingsProof.write(location, "experiments/scan/" + file, rows),
                            "The authentic measured model reads the independently authored grid");
                }
            }
            verify(Session.openProject(location), "The counting fixture opens: " + kind + " " + Session.lastError);
            const project = Session.project;
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 10000,
                "Loading and calculating the test fixture finishes outside the table count");
            verify(Work.install(project, kind, count, project.currentStructure, project.currentExperiment),
                "The native model starts with exactly " + count + " rows");
            return project;
        }

        function idle(table) {
            return !table.measureRunning && !table.refitting && !Work.pendingWork(table);
        }
        function showsFirstRow(table) {
            return table.visible && table.drawn && table.itemAtIndex(0) !== null;
        }
        readonly property var openingFields: ["hiddenRows", "hiddenCalls", "measuredRows", "measuredCells"]

        function exceedingOpening(actual, smaller) {
            return smaller ? openingFields.filter(field => actual[field] > smaller[field]) : [];
        }
        function exceedingEdit(actual) {
            return actual.otherCalls > 0 || actual.measuredCells > 0;
        }

        function firstText(table, kind) {
            const row = table.itemAtIndex(0);
            const name = ({
                atoms: "atomSite.label.0", measured: "data.intensityMeas.0", parameters: "parameters.value.0"
            })[kind];
            return name ? Ui.find(row, name, true)?.text
                : Render.texts(row).find(label => label.text?.endsWith(" K"))?.text;
        }

        function openTable(data, count) {
            const project = openProject(data.tag, count);
            const group = createTemporaryObject(data.component, page, {width: 1150});
            verify(group, "The production group exists before its table binds to the measured model");
            const table = Render.descendants(group).find(item => item.objectName === data.table);
            verify(table, "The production group exposes its table: " + data.table);
            table.width = 1150;
            table.maxRowCountShow = visibleRows;
            Work.watchMeasurement(table.measuringHost);
            Work.begin();
            if (data.tag === "atoms")
                group.structure = project.currentStructure;
            else if (data.tag === "measured")
                group.experiment = project.currentExperiment;
            else
                group.project = project;
            verify(Work.owns(data.tag === "parameters" ? table.sourceModel.sourceModel : table.sourceModel),
                "The real table is reading the instrumented native model");
            tryCompare(table, "count", count, 4000, "The table consumes all rows of the instrumented native model");
            return {group, table};
        }
        function closeTable(group) {
            group.destroy();
            wait(0);
            Session.closeProject();
        }

        function observe(data, count, smaller) {
            const {group, table} = openTable(data, count);
            const snapshot = () => Work.snapshot(visibleRows);
            tryVerify(() => exceedingOpening(snapshot(), smaller).length > 0 ||
                           (showsFirstRow(table) && idle(table)), 18000,
                "The table begins showing rows and either settles or exceeds the smaller model work");
            const opening = snapshot();
            let edit = null, back = null;
            // Once opening has already failed, unrelated pending width work must not be attributed to an edit.
            if (showsFirstRow(table) && idle(table)) {
                verify(grabImage(surface).width > 0, "The table has rendered its current window");
                const whole = Array.from({length: visibleRows}, (_, row) => table.itemAtIndex(row));
                verify(whole.every(row => row && row.visible && row.y >= table.contentY - 0.6
                    && row.y + row.height <= table.contentY + table.height + 0.6),
                    "Ten beginning rows are fully in the table viewport");

                pages.currentIndex = 1;
                tryVerify(() => !table.onScreen, 3000, "The other page is current before returning");
                Work.begin();
                pages.currentIndex = 0;
                tryVerify(() => table.onScreen && showsFirstRow(table) && idle(table), 18000,
                    "The original page is shown and settled again without a model change");
                back = snapshot();

                const old = firstText(table, data.tag);
                verify(typeof old === "string" && old.length > 0, "The first row has a visible value before the edit");
                Work.begin();
                Work.changeFirst();
                const typed = ({atoms: "Za", datasets: "4.125 K", measured: "164.125", parameters: "5.9873"})[data.tag];
                tryVerify(() => data.tag === "parameters"
                    ? Array.from({length: visibleRows}, (_, row) => table.itemAtIndex(row)).some(item =>
                        Render.texts(item).some(label => label.text === typed))
                    : firstText(table, data.tag) === typed, 5000,
                    "The one native mutation reaches its drawn value: " + typed);
                tryVerify(() => exceedingEdit(snapshot()) || idle(table), 18000,
                    "The single edit settles or proves that it rebuilt unrelated rows");
                edit = snapshot();
            }
            console.log("TABLE_WORK " + JSON.stringify({kind: data.tag, count, opening, edit, back}));
            closeTable(group);
            return {opening, edit, back};
        }

        function pendingNumber(kind, count) {
            if (kind === "atoms")
                return {row: count / 2, name: "atomSite.occupancy.", text: "0.123456"};
            if (kind === "datasets")
                return {row: count / 2, name: "", text: "99.875 K"};
            if (kind === "measured")
                return {row: 156, name: "", text: "46.240012345"};
            return {row: Math.floor(count / 2), name: "parameters.value.", text: "10.2864"};
        }
        function numberLabel(table, probe) {
            const row = table.itemAtIndex(probe.row);
            return probe.name ? row && Ui.find(row, probe.name + probe.row, true)
                : Render.texts(row).find(label => label.text === probe.text);
        }
        function tableCases() {
            return [
                {tag: "atoms", sizes: [120, 600], component: atoms, table: "atomSites.list"},
                {tag: "datasets", sizes: [240, 720, 1200], component: datasets, table: "datasets.list"},
                {tag: "measured", sizes: [97, 1507], component: measured, table: "data.list"},
                {tag: "parameters", sizes: [64, 173], component: parameters, table: "parameters.list"}
            ];
        }
        function test_bounded_native_work_data() { return tableCases(); }
        function test_bounded_native_work(data) {
            let smaller = null;
            const problems = [];
            for (const count of data.sizes) {
                const actual = observe(data, count, smaller);
                for (const field of exceedingOpening(actual.opening, smaller))
                    problems.push(count + " opening " + field + " " + actual.opening[field] + " > " + smaller[field]);
                if (!smaller)
                    smaller = actual.opening;
                if (actual.edit && exceedingEdit(actual.edit))
                    problems.push(count + " edit reads outside row 0 or makes measuring cells: " + JSON.stringify(actual.edit));
                if (actual.back && (actual.back.otherCalls > 0 || actual.back.changedCalls > 0 || actual.back.measuredCells > 0))
                    problems.push(count + " return repeats native reads or width cells: " + JSON.stringify(actual.back));
            }
            verify(problems.length === 0, "ADR-0103 visible work and stable widths: " + problems.join("; "));
        }

        function test_widest_value_data() { return tableCases(); }
        function test_widest_value(data) {
            const count = data.sizes[data.sizes.length - 1];
            const {group, table} = openTable(data, count);
            tryVerify(() => showsFirstRow(table), 18000, "The real table draws before scrolling to its wide value");
            const probe = pendingNumber(data.tag, count);
            verify(table.itemAtIndex(probe.row) === null, "The widest authored spelling starts outside the rendered rows");
            table.positionViewAtIndex(probe.row, ListView.Contain);
            tryVerify(() => {
                const label = numberLabel(table, probe);
                if (!label || label.text !== probe.text || label.truncated
                    || label.font.pixelSize !== EaStyle.Sizes.fontPixelSize)
                    return false;
                const ink = Render.glyphInk(label, table, metrics, probe.text);
                if (!ink?.paints)
                    return false;
                const full = ink.natural, shown = ink.visible;
                return shown.left <= full.x + 0.6 && shown.right >= full.x + full.width - 0.6
                    && shown.top <= full.y + 0.6 && shown.bottom >= full.y + full.height - 0.6;
            }, 4000, "The whole authored widest spelling is visible at ordinary font size: " + probe.text);
            verify(grabImage(surface).width > 0, "The whole number reaches the rendered table");
            console.log("TABLE_WIDEST " + JSON.stringify({kind: data.tag, count, row: probe.row, text: probe.text}));
            closeTable(group);
        }
    }
}
