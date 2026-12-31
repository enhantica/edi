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
                // Both projects edit the same measured phase. Three sites use isotropic
                // displacement and the bank uses one isotropic extinction coefficient.
                const phase = "structures/cosio_2k5.edi";
                const structure = SettingsProof.text(location, phase);
                verify(SettingsProof.write(location, phase, structure
                    .replace(/^(O[123] .* )Uani$/gm, "$1Uiso").replace(/^O[123] 0\.003\(\).*\n/gm, "")));
                const bank = "experiments/heidi_2k5.edi";
                const experiment = SettingsProof.text(location, bank);
                verify(SettingsProof.write(location, bank, experiment
                    .replace("larson-anisotropic", "larson-isotropic")
                    .replace(/(?:^_extinction\.coefficient_[0-9]+ [^\n]+\n)+/m, "_extinction.coefficient 0()\n")));
                const omitted = count === 64 ? ["55k", "300k"] : ["300k"];
                const metadata = SettingsProof.text(location, "project.edi");
                verify(SettingsProof.write(location, "project.edi", metadata.replace(/^heidi_300k\nheidi_55k\nheidi_2k5/m,
                    count === 64 ? "heidi_2k5" : "heidi_2k5\nheidi_55k")));
                for (const suffix of omitted) {
                    verify(SettingsProof.remove(location, "experiments/heidi_" + suffix + ".edi"));
                    verify(SettingsProof.remove(location, "structures/cosio_" + suffix + ".edi"));
                }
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
                "The native counting model is attached to the loaded project");
            return project;
        }

        function rowDrawn(table, row) {
            const item = table.itemAtIndex(row);
            return table.onScreen && table.drawn && table.opacity > 0 && Ui.rendered(item) && item.opacity > 0;
        }
        function idle(table) {
            return !table.measureRunning && !table.refitting && !Work.pendingWork(table);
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
            Work.begin();
            const started = Date.now();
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
            return {shell, table, frame, started};
        }

        function settled(table, since, started, action, usable = () => true, row = 0) {
            const deadline = started + 18000;
            let previous = "";
            let lastFrame = since;
            for (let stable = 0; stable < 2;) {
                const remaining = deadline - Date.now();
                if (remaining <= 0)
                    break;
                frames.target.update();
                if (!waitForRendering(frames.target.contentItem, Math.min(remaining, 1000)) || frames.count <= lastFrame)
                    continue;
                lastFrame = frames.count;
                const state = JSON.stringify([Work.snapshot(visibleRows), table.columnWidths]);
                const ready = rowDrawn(table, row) && table.laidOut && idle(table)
                    && !Session.project.calculating && usable();
                stable = ready && state === previous ? stable + 1 : 0;
                previous = state;
                if (stable >= 2) {
                    const counted = Work.snapshot(visibleRows);
                    counted.elapsed = Math.max(1, Date.now() - started);
                    return counted;
                }
            }
            const counted = Work.snapshot(visibleRows);
            console.log("TABLE_UNSETTLED " + JSON.stringify({action, usable: usable(), frames: frames.count - since, counted}));
            counted.elapsed = Date.now() - started;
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
        function editRelation(table, count) {
            const source = lengthCell(table, "b"), dependent = lengthCell(table, "c");
            verify(source && dependent, "The two named lengths are both visible in their own rows");
            compare(source.text, "5.9872", "The authored source has its starting value");
            compare(dependent.item.value, 2.9936, "The authored constraint already drives the dependent");
            const point = Ui.pointerAfterFrame(test, frames.target, source);
            const frame = frames.count;
            Work.begin();
            const started = Date.now();
            mouseClick(source, point.x, point.y, Qt.LeftButton, Qt.NoModifier, Ui.pressDelayFor(source));
            const popup = Ui.openedParameterPopup(test, source);
            const editor = Ui.parameterValue(test, source, popup);
            Ui.clickDrawn(test, frames.target, editor);
            verify(SettingsProof.type(editor, "6.2") && SettingsProof.key(editor, Qt.Key_Return),
                "A real typed edit confirms the source length");
            // The edit may rebuild the delegate and already dismiss its popup.
            if (popup?.opened && typeof popup.close === "function")
                popup.close();
            const edited = settled(table, frame, started, "Editing the constrained length", () =>
                lengthCell(table, "b")?.text === "6.2" && lengthCell(table, "c")?.text === "3.1");
            compare(table.count, count, "The edited project keeps all of its own Parameters rows");
            compare(table.sourceModel.sourceModel.count, count, "The native registry keeps its authored inventory after the edit");
            return edited;
        }

        function observe(data, count) {
            const shown = openTable(data, count);
            const table = shown.table;
            try {
                const opening = settled(table, shown.frame, shown.started, "Opening " + data.tag);
                compare(table.count, count, "The table has all authored rows before any edit");
                if (data.tag === "parameters")
                    compare(table.sourceModel.sourceModel.count, count, "The native registry has the same authored inventory");
                let back = null, edit = null;
                if (!opening.unsettled) {
                    const frame = frames.count;
                    Work.begin();
                    const started = Date.now();
                    pages.currentIndex = 1;
                    frames.target.update();
                    verify(waitForRendering(frames.target.contentItem) && !table.onScreen,
                        "A real frame shows the other page before returning");
                    pages.currentIndex = 0;
                    back = settled(table, frame, started, "Leaving and returning to " + data.tag);
                    if (!back.unsettled && data.tag === "parameters")
                        edit = editRelation(table, count);
                }
                console.log("TABLE_WORK " + JSON.stringify({kind: data.tag, count, opening, back, edit}));
                return {opening, back, edit};
            } finally {
                shown.shell.destroy();
                Session.closeProject();
            }
        }

        function pendingNumber(table, kind, count) {
            if (kind === "atoms")
                return {row: count / 2, name: "atomSite.occupancy.", text: "0.123456"};
            if (kind === "datasets")
                return {row: count / 2, text: "0.000123456 K"};
            if (kind === "measured")
                return {row: 156, text: "46.240012345"};
            const row = Array.from({length: table.count}, (_, index) => index).find(index =>
                table.sourceModel.parameterAt(index)?.fullName === "cosio_55k.cell.length_a");
            verify(row !== undefined && row >= visibleRows, "The authored 55 K value is beyond the first ten rows");
            return {row, name: "parameters.value.", text: "10.2869"};
        }
        function numberLabel(table, probe, kind) {
            const row = table.itemAtIndex(probe.row);
            return probe.name ? row && Ui.find(row, probe.name + probe.row, true)
                : Render.descendants(row).find(label =>
                    typeof label.shownNumber === "string" && label.position === (kind === "measured"));
        }
        function wholeSpelling(text, authored) {
            if (text === authored)
                return true;
            const unit = authored.endsWith(" K") ? " K" : "";
            if (!text.endsWith(unit) || text.length >= authored.length)
                return false;
            const digits = text.slice(0, text.length - unit.length).replace(/×10([⁻⁰¹²³⁴⁵⁶⁷⁸⁹]+)/,
                (_, power) => "e" + Array.from(power, digit => "-0123456789"["⁻⁰¹²³⁴⁵⁶⁷⁸⁹".indexOf(digit)]).join(""));
            if (!/^(?:[0-9]+(?:\.[0-9]+)?|\.[0-9]+)(?:e-?[0-9]+)?$/.test(digits))
                return false;
            const value = Number(authored.slice(0, authored.length - unit.length));
            const shown = Number(digits);
            for (let precision = 1; precision < authored.length - unit.length; ++precision)
                if (shown === Number(value.toPrecision(precision))) return true;
            return false;
        }
        function tableCases() {
            return [
                {tag: "atoms", sizes: [120, 600], component: atoms, table: "atomSites.list"},
                {tag: "datasets", sizes: [240, 720, 1200], component: datasets, table: "datasets.list"},
                {tag: "measured", sizes: [97, 1507], component: measured, table: "data.list"},
                {tag: "parameters", sizes: [64, 144], component: parameters, table: "parameters.list"}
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
            const timings = data.tag === "datasets" ? ["opening"] : data.tag === "parameters" ? ["edit", "back"] : [];
            const [small, large] = [evidence[0], evidence[evidence.length - 1]];
            for (const action of timings) {
                if (!small[action] || !large[action] || small[action].unsettled || large[action].unsettled)
                    continue;
                const ratio = large[action].elapsed / small[action].elapsed;
                console.log("TABLE_WINDOW_RATIO " + JSON.stringify({kind: data.tag, action, ratio}));
                if (ratio > 6)
                    problems.push(data.tag + " " + action + " takes " + ratio.toFixed(2) + " times as long to settle (limit 6)");
            }
            verify(problems.length === 0, "ADR-0103 visible work and stable widths: " + problems.join("; "));
        }

        function test_widest_value_data() { return tableCases(); }
        function test_widest_value(data) {
            const count = data.sizes[data.sizes.length - 1];
            const shown = openTable(data, count);
            const table = shown.table;
            tryVerify(() => {
                frames.target.update();
                return frames.count > shown.frame && rowDrawn(table, 0);
            }, 18000, "The table draws its first row before the offscreen value is exposed");
            const probe = pendingNumber(table, data.tag, count);
            const drawnNumber = () => {
                const label = numberLabel(table, probe, data.tag);
                const text = label?.text ?? "";
                const ink = Render.glyphInk(label, table, metrics, text);
                if (!ink?.paints)
                    return {text: "", whole: false};
                const room = label.width - label.leftPadding - label.rightPadding;
                const needed = metrics.advanceWidth(text);
                const full = ink.natural, visible = ink.visible;
                const whole = !label.truncated && label.font.pixelSize === EaStyle.Sizes.fontPixelSize
                    && room + 0.6 >= needed
                    && visible.left <= full.x + 0.6 && visible.right >= full.x + full.width - 0.6
                    && visible.top <= full.y + 0.6 && visible.bottom >= full.y + full.height - 0.6;
                return {text, whole, room, needed};
            };
            let first = null;
            const onFrame = () => {
                if (first === null && rowDrawn(table, probe.row))
                    first = drawnNumber();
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
                const rest = settled(table, frames.count, Date.now(), "Sizing the exposed " + data.tag + " row",
                    () => true, probe.row);
                verify(!rest.unsettled, "The exposed row finishes any permitted late sizing");
                const atRest = drawnNumber();
                console.log("TABLE_WIDEST " + JSON.stringify({kind: data.tag, count, first, atRest}));
                const problems = [];
                if (first.text !== "" && (!first.whole || !wholeSpelling(first.text, probe.text)))
                    problems.push("first frame shows a clipped or wrong spelling");
                if (atRest.text !== probe.text || !atRest.whole)
                    problems.push("resting frame does not fit the complete authored value at its normal size");
                verify(!problems.length, probe.text + " — " + problems.join(", "));
            } finally {
                frames.target.frameSwapped.disconnect(onFrame);
                shown.shell.destroy();
                Session.closeProject();
            }
        }
    }
}
