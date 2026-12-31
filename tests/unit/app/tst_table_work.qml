// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Window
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
    Component {
        id: groupShell
        SideBarGroup { title: "Test table"; collapsed: true }
    }
    SignalSpy {
        id: frames
        target: surface.Window.window
        signalName: "frameSwapped"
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
                location = SettingsProof.copyProject(Probe.repoUrl("docs/user/cli/sc-neut-cwl_cosio-heidi/project"));
                const file = "analysis/analysis.edi";
                const analysis = SettingsProof.text(location, file);
                verify(SettingsProof.write(location, file, analysis +
                    '\nloop_\n_alias.id\n_alias.parameter_unique_name\n' +
                    'source cosio_2k5.cell.length_b\ndependent cosio_2k5.cell.length_c\n' +
                    'loop_\n_constraint.expression\n"dependent = source / 2"\n'),
                    "The authored dependency makes length c half of length b");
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
        function openTable(data, count) {
            const project = openProject(data.tag, count);
            const shell = createTemporaryObject(groupShell, page, {width: 1170});
            verify(shell && shell.collapsed, "The real group starts folded");
            const group = createTemporaryObject(data.component, shell.contentItem, {width: 1150});
            verify(group, "The real table group exists before opening");
            const table = Render.descendants(group).find(item => item.objectName === data.table);
            verify(table, "The production group exposes its table: " + data.table);
            table.width = 1150;
            table.maxRowCountShow = visibleRows;
            Work.watchMeasurement(table.measuringHost);
            const point = Ui.pointerAfterFrame(test, frames.target, shell.titleArea);
            const frame = frames.count;
            let first = 0;
            const onFrame = () => {
                if (!first && showsFirstRow(table) && Ui.rendered(table.itemAtIndex(0)))
                    first = Date.now();
            };
            frames.target.frameSwapped.connect(onFrame);
            const start = Date.now();
            Work.begin();
            try {
                mouseClick(shell.titleArea, point.x, point.y, Qt.LeftButton, Qt.NoModifier, Ui.pressDelayFor(shell.titleArea));
                verify(!shell.collapsed, "A pointer press opens the real group");
                if (data.tag === "atoms")
                    group.structure = project.currentStructure;
                else if (data.tag === "measured")
                    group.experiment = project.currentExperiment;
                else
                    group.project = project;
                verify(Work.owns(data.tag === "parameters" ? table.sourceModel.sourceModel : table.sourceModel),
                    "The real table reads the instrumented native model");
                tryCompare(table, "count", count, 4000, "The table has the authored row inventory");
                tryVerify(() => { frames.target.update(); return first > 0; }, 18000,
                    "Opening the real group reaches its first usable window frame");
                return {shell, table, frame, firstFrame: Math.max(1, first - start)};
            } finally {
                frames.target.frameSwapped.disconnect(onFrame);
            }
        }

        function settled(table, since, action, usable = () => true) {
            const deadline = Date.now() + 18000;
            let previous = "";
            for (let stable = 0; stable < 2;) {
                const remaining = deadline - Date.now();
                if (remaining <= 0)
                    break;
                frames.target.update();
                if (!waitForRendering(frames.target.contentItem, Math.min(remaining, 1000)))
                    continue;
                const counters = JSON.stringify(Work.snapshot(visibleRows));
                stable = frames.count > since && showsFirstRow(table) && idle(table) &&
                    !Session.project.calculating && usable() && counters === previous ? stable + 1 : 0;
                previous = counters;
                if (stable >= 2)
                    return Work.snapshot(visibleRows);
            }
            const counted = Work.snapshot(visibleRows);
            console.log("TABLE_UNSETTLED " + JSON.stringify({action, usable: usable(), frames: frames.count - since, counted}));
            counted.unsettled = true;
            return counted;
        }

        function lengthCell(table, axis) {
            const name = "cosio_2k5.cell.length_" + axis;
            for (let row = 0; row < visibleRows; ++row) {
                const cell = Render.descendants(table.itemAtIndex(row)).find(item =>
                    item.objectName === "parameters.value." + row && item.item?.fullName === name);
                if (cell)
                    return cell;
            }
            return null;
        }
        function editRelation(table) {
            const source = lengthCell(table, "b"), dependent = lengthCell(table, "c");
            verify(source && dependent, "The two named lengths are both visible in their own rows");
            compare(source.text, "5.9872", "The authored source has its starting value");
            compare(dependent.item.value, 2.9936, "The authored constraint already drives the dependent");
            const frame = frames.count;
            Work.begin();
            Ui.clickDrawn(test, frames.target, source);
            const popup = Ui.openedParameterPopup(test, source);
            const editor = Ui.parameterValue(test, source, popup);
            Ui.clickDrawn(test, frames.target, editor);
            verify(SettingsProof.type(editor, "6.2") && SettingsProof.key(editor, Qt.Key_Return),
                "A real typed edit confirms the source length");
            // The edit may rebuild the delegate and already dismiss its popup.
            if (popup?.opened && typeof popup.close === "function")
                popup.close();
            return settled(table, frame, "Editing the constrained length", () =>
                lengthCell(table, "b")?.text === "6.2" && lengthCell(table, "c")?.text === "3.1");
        }

        function observe(data, count) {
            const shown = openTable(data, count);
            const table = shown.table;
            try {
                const opening = settled(table, shown.frame, "Opening " + data.tag);
                const firstFrame = shown.firstFrame;
                let back = null, edit = null;
                if (!opening.unsettled) {
                    const frame = frames.count;
                    Work.begin();
                    pages.currentIndex = 1;
                    frames.target.update();
                    verify(waitForRendering(frames.target.contentItem) && !table.onScreen,
                        "A real frame shows the other page before returning");
                    pages.currentIndex = 0;
                    back = settled(table, frame, "Leaving and returning to " + data.tag);
                    if (!back.unsettled && data.tag === "parameters")
                        edit = editRelation(table);
                }
                console.log("TABLE_WORK " + JSON.stringify({kind: data.tag, count, opening, back, edit, firstFrame}));
                return {opening, back, edit, firstFrame};
            } finally {
                shown.shell.destroy();
                Session.closeProject();
            }
        }

        function pendingNumber(kind, count) {
            if (kind === "atoms")
                return {row: count / 2, name: "atomSite.occupancy.", text: "0.123456"};
            if (kind === "datasets")
                return {row: count / 2, name: "", text: "0.000123456 K"};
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
            const evidence = data.sizes.map(count => observe(data, count));
            const problems = [];
            for (const [index, actual] of evidence.entries()) {
                const size = data.sizes[index];
                for (const action of ["opening", "back", "edit"]) {
                    const reads = actual[action], small = evidence[0][action];
                    if (!reads)
                        continue;
                    if (reads.unsettled)
                        problems.push(size + " " + action + " did not reach a settled frame");
                    if (!small)
                        continue;
                    for (const [key, fixed] of [["hiddenCalls", 24], ["measuredCells", 24]]) {
                        if (index && reads[key] > Math.max(small[key], fixed))
                            problems.push(size + " " + action + " " + key + " " + reads[key] + " > " + Math.max(small[key], fixed));
                    }
                    if (action === "edit" && reads.unrelatedCalls !== 0)
                        problems.push(size + " edit reads the unrelated parameter " + reads.unrelatedCalls + " times");
                }
            }
            if (data.tag === "datasets") {
                const ratio = evidence[evidence.length - 1].firstFrame / evidence[0].firstFrame;
                console.log("TABLE_OPEN_RATIO " + ratio);
                if (ratio > 6)
                    problems.push("Datasets takes " + ratio.toFixed(2) + " times as long to show its first rows (limit 6)");
            }
            verify(problems.length === 0, "ADR-0103 visible work and stable widths: " + problems.join("; "));
        }

        function test_widest_value_data() { return tableCases(); }
        function test_widest_value(data) {
            const count = data.sizes[data.sizes.length - 1];
            const shown = openTable(data, count);
            const table = shown.table;
            const probe = pendingNumber(data.tag, count);
            const whole = () => {
                const label = numberLabel(table, probe);
                if (!label || label.text !== probe.text || label.truncated
                    || label.font.pixelSize !== EaStyle.Sizes.fontPixelSize)
                    return false;
                const ink = Render.glyphInk(label, table, metrics, probe.text);
                const room = label.width - label.leftPadding - label.rightPadding;
                if (!ink?.paints || room + 0.6 < metrics.advanceWidth(probe.text))
                    return false;
                const full = ink.natural, visible = ink.visible;
                return visible.left <= full.x + 0.6 && visible.right >= full.x + full.width - 0.6
                    && visible.top <= full.y + 0.6 && visible.bottom >= full.y + full.height - 0.6;
            };
            let first = null;
            const onFrame = () => {
                const row = table.itemAtIndex(probe.row);
                if (first === null && table.opacity > 0 && Ui.rendered(row) && row.opacity > 0)
                    first = whole();
            };
            try {
                verify(table.itemAtIndex(probe.row) === null, "The authored value starts outside the rendered rows");
                if (data.tag === "datasets") {
                    metrics.font = Qt.font({family: EaStyle.Fonts.fontFamily, pixelSize: EaStyle.Sizes.fontPixelSize});
                    verify(probe.row >= 100 && probe.row < count - 100
                        && metrics.advanceWidth(probe.text) > metrics.advanceWidth("0000.000 K"),
                        "The 1200-row value is outside both samples and wider than the ordinary reserve");
                }
                frames.target.frameSwapped.connect(onFrame);
                table.positionViewAtIndex(probe.row, ListView.Contain);
                tryVerify(() => { frames.target.update(); return first !== null; }, 4000,
                    "The widest row reaches its first actual window frame");
                tryVerify(() => idle(table), 18000, "The exposed row finishes any permitted late sizing");
                frames.target.update();
                verify(waitForRendering(frames.target.contentItem), "The resting width reaches the window");
                console.log("TABLE_WIDEST " + JSON.stringify({kind: data.tag, count, first, atRest: whole()}));
                verify(first && whole(), "The whole authored number is unclipped at the first exposed frame and at rest: " + probe.text);
            } finally {
                frames.target.frameSwapped.disconnect(onFrame);
                shown.shell.destroy();
                Session.closeProject();
            }
        }
    }
}
