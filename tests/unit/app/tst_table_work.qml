// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents
import EasyApplication.Gui.Elements as EaElements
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
    Binding {
        target: EaStyle.Sizes
        property: "fontPixelSize"
        value: test.largerFont
        when: test.largerFont > 0
        restoreMode: Binding.RestoreBindingOrValue
    }

    // Only the shared column solver is used here. There is no source model or
    // Atom sites width store. The inputs come from authored strings and Qt fonts.
    Component {
        id: exactAtomColumns
        DataTable {
            id: reference
            y: -2000
            opacity: 0
            property int authoredCount: 0
            property real typeWidth: 0
            scrollsInSidebar: true
            narrowsFirst: true
            codeArrowRoom: AppSizes.listArrowRoom
            columnKinds: ["index", "name", typeWidth, "value", "value", "value", "code", "value", "control"]
            columns: [numberColumnWidthFor(authoredCount), -1, columnKinds[2],
                -1, -1, -1, -1, -1, controlColumnWidth]

            FontMetrics {
                id: atomGlyph
                readonly property var icon: EaStyle.Fonts.icon(ParameterNames.categoryIcon("atom_site", ""))
                font.family: icon.family
                font.styleName: icon.style
                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
            }
            FontMetrics {
                id: caretGlyph
                readonly property var icon: EaStyle.Fonts.icon("fa-solid:caret-down")
                font.family: icon.family
                font.styleName: icon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            }
            SearchableComboBox {
                id: wyckoff
                inTable: true
                horizontalAlignment: Text.AlignRight
                displayText: "1a"
            }
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {}
                HeaderLabel { uid: "atom_site.id" }
                HeaderLabel { uid: "atom_site.type_symbol" }
                HeaderLabel { uid: "atom_site.fract_x" }
                HeaderLabel { uid: "atom_site.fract_y" }
                HeaderLabel { uid: "atom_site.fract_z" }
                HeaderLabel { uid: "atom_site.wyckoff_letter" }
                HeaderLabel { uid: "atom_site.occupancy" }
                EaComponents.ListViewLabel {}
            }
            function positions(labels, numbers, types, count) {
                const px = EaStyle.Sizes.fontPixelSize;
                const font = Qt.font({family: EaStyle.Fonts.fontFamily, pixelSize: px});
                const bold = Qt.font({family: EaStyle.Fonts.fontFamily, pixelSize: px, bold: true});
                const margin = AppSizes.tableCellMargin;
                const extent = text => Math.max(metrics.advanceWidth(text), metrics.tightBoundingRect(text).width);
                metrics.font = font;
                // Reserve the widest available or authored type with both glyphs
                // and the two half-em gaps. Measuring it here needs no Row polish.
                const widestType = types.reduce((width, text) => Math.max(width, metrics.advanceWidth(text)), 0);
                typeWidth = Math.ceil(widestType + atomGlyph.advanceWidth(atomGlyph.icon.text)
                    + caretGlyph.advanceWidth(caretGlyph.icon.text) + px + 2 * margin);
                authoredCount = count;
                metrics.font = bold;
                const widestLabel = labels.reduce((widest, label) => Math.max(widest, extent(label)), 0);
                const labelWidth = Math.ceil(widestLabel + metrics.averageCharacterWidth + 2 * margin);
                contentWidths = [0, labelWidth, 0, 0, 0, 0,
                    Math.ceil(wyckoff.fittedWidth + Math.max(0, codeInset) + margin), 0, 0];
                const shortest = Math.ceil(NumberText.widestShortest(new Set(numbers), metrics)) + 1 + 2 * margin;
                numberNeeds = {3: shortest, 4: shortest, 5: shortest, 7: shortest};
                fitColumns();
                combineWidths();
                let x = rowPadding;
                return ruledWidths.map(width => {
                    const cell = {x, width};
                    x += width + EaStyle.Sizes.tableColumnSpacing;
                    return cell;
                });
            }
        }
    }

    TestCase {
        id: test
        name: "TableWork"
        when: windowShown
        readonly property int visibleRows: 10
        readonly property string scanFixture: "tests/fixtures/correlations/scan-sequential"
        property var settings
        property int largerFont: 0
        readonly property string largestAtomName: "WWWWWWWWWWWWWW"
        readonly property string renamedWideAtom: "WWWWWWWWWWWWWWWWWW"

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
            largerFont = 0;
            Session.closeProject();
            Preferences.analysisShowNotMeasured = settings[0];
            Preferences.analysisShowBySymmetry = settings[1];
            Preferences.analysisShowByConstraint = settings[2];
            Preferences.analysisShowFixedSettings = settings[3];
        }

        function atomRepeats(count) {
            return count === 600 ? [5, 5, 4] : count === 120 ? [4, 5, 1] : [1, 1, 1];
        }

        function atomRows(count) {
            // Six sites per conventional cell, all explicit in P1.
            const [a, b, c] = atomRepeats(count);
            const basis = [["La", 0, 0, 0, 0.5], ["Ba", 0, 0, 0, 0.5], ["Co", 0.5, 0.5, 0.5, 1],
                ["O", 0, 0.5, 0.5, 1], ["Ob", 0.5, 0, 0.5, 1], ["Oc", 0.5, 0.5, 0, 1]];
            const decimal = value => String(Number(value.toFixed(6)));
            const rows = [];
            for (let i = 0; i < a; ++i)
                for (let j = 0; j < b; ++j)
                    for (let k = 0; k < c; ++k)
                        for (const [label, x, y, z, occupancy] of basis) {
                            const first = i === 0 && j === 0 && k === 0;
                            const id = rows.length === count / 2 ? largestAtomName
                                : first && label === "La" ? "WWWWWWWW"
                                : first ? label : `${label}_${i}_${j}_${k}`;
                            rows.push([id, label.startsWith("O") ? "O" : label,
                                decimal((x + i) / a), decimal((y + j) / b), decimal((z + k) / c), "a",
                                rows.length === count / 2 ? "0.123456" : String(occupancy), "0.5", "Biso"]);
                        }
            return rows;
        }

        function openProject(kind, count) {
            let location;
            if (kind === "atoms") {
                location = SettingsProof.copyProject(Probe.repoUrl("docs/user/cli/pd-neut-cwl_lbco-hrpt/project"));
                const file = "structures/lbco.edi";
                const repeat = atomRepeats(count);
                let header = SettingsProof.text(location, file).split("loop_")[0].replace('"P m -3 m"', '"P 1"')
                    .replace(/^_space_group\.coord_system_code [^\n]+/m, "_space_group.it_number 1");
                for (const [index, axis] of ["a", "b", "c"].entries())
                    header = header.replace(new RegExp("_cell.length_" + axis + " [^\n]+"), "_cell.length_" + axis + " " + 3.88 * repeat[index]);
                const fields = ["id", "type_symbol", "fract_x", "fract_y", "fract_z",
                    "wyckoff_letter", "occupancy", "adp_iso", "adp_type"];
                const rows = atomRows(count);
                verify(SettingsProof.write(location, file, header + "\nloop_\n" +
                    fields.map(field => "_atom_site." + field).join("\n") + "\n" + rows.map(row => row.join(" ")).join("\n") + "\n"),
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
        function openTable(data, count, project = openProject(data.tag, count), capture = null) {
            const shell = createTemporaryObject(groupShell, page, {width: 1170});
            verify(shell && shell.collapsed, "The real group starts folded");
            const group = createTemporaryObject(data.component, shell.contentItem, {width: 1150});
            verify(group, "The real table group exists before opening");
            const table = Render.descendants(group).find(item => item.objectName === data.table);
            verify(table, "The production group exposes its table: " + data.table);
            table.width = data.width ?? 1150;
            table.maxRowCountShow = visibleRows;
            Work.watchMeasurement(table.measuringHost);
            if (capture)
                group.structure = project.currentStructure;
            const point = Ui.pointerAfterFrame(test, frames.target, shell.titleArea);
            const frame = frames.count;
            if (capture)
                capture(table);
            Work.begin();
            const started = Date.now();
            mouseClick(shell.titleArea, point.x, point.y, Qt.LeftButton, Qt.NoModifier, Ui.pressDelayFor(shell.titleArea));
            verify(!shell.collapsed, "A pointer press opens the real group");
            if (data.tag === "atoms") {
                if (!capture)
                    group.structure = project.currentStructure;
            } else if (data.tag === "measured")
                group.experiment = project.currentExperiment;
            else
                group.project = project;
            verify(Work.owns(data.tag === "parameters" ? table.sourceModel.sourceModel : table.sourceModel),
                "The real table reads the instrumented native model");
            return {shell, table, frame, started, project};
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
        function editValue(table, source, value, description, usable) {
            const point = Ui.pointerAfterFrame(test, frames.target, source);
            const frame = frames.count;
            Work.begin();
            const started = Date.now();
            mouseClick(source, point.x, point.y, Qt.LeftButton, Qt.NoModifier, Ui.pressDelayFor(source));
            const popup = Ui.openedParameterPopup(test, source);
            const editor = Ui.parameterValue(test, source, popup);
            Ui.clickDrawn(test, frames.target, editor);
            verify(SettingsProof.type(editor, value) && SettingsProof.key(editor, Qt.Key_Return),
                "A real typed edit confirms the authored value");
            // The edit may rebuild the delegate and already dismiss its popup.
            if (popup?.opened && typeof popup.close === "function")
                popup.close();
            return settled(table, frame, started, description, usable);
        }
        function editRelation(table, count) {
            const source = lengthCell(table, "b"), dependent = lengthCell(table, "c");
            verify(source && dependent, "The two named lengths are both visible in their own rows");
            compare(source.text, "5.9872", "The authored source has its starting value");
            compare(dependent.item.value, 2.9936, "The authored constraint already drives the dependent");
            const edited = editValue(table, source, "6.2", "Editing the constrained length", () =>
                lengthCell(table, "b")?.text === "6.2" && lengthCell(table, "c")?.text === "3.1");
            compare(table.count, count, "The edited project keeps all of its own Parameters rows");
            compare(table.sourceModel.sourceModel.count, count, "The native registry keeps its authored inventory after the edit");
            return edited;
        }
        function editOccupancy(table, count) {
            const cell = () => Ui.find(table.itemAtIndex(0), "atomSite.occupancy.0", true);
            compare(cell()?.text, "0.5", "The first authored site's occupancy is drawn before the edit");
            const edited = editValue(table, cell(), "0.44", "Editing one atom site's occupancy", () =>
                cell()?.text === "0.44");
            compare(table.count, count, "An occupancy edit preserves the full Atom sites inventory");
            return edited;
        }

        function leaveAndReturn(table, action, usable = () => true) {
            const frame = frames.count;
            Work.begin();
            const started = Date.now();
            pages.currentIndex = 1;
            frames.target.update();
            verify(waitForRendering(frames.target.contentItem) && !table.onScreen,
                "A real frame shows the other page before returning");
            pages.currentIndex = 0;
            return settled(table, frame, started, action, usable);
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
                    back = leaveAndReturn(table, "Leaving and returning to " + data.tag);
                    if (!back.unsettled && data.tag === "parameters")
                        edit = editRelation(table, count);
                    if (!back.unsettled && data.tag === "atoms")
                        edit = editOccupancy(table, count);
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
                    if (action === "edit" && data.tag === "parameters" && reads.unrelatedCalls !== 0)
                        problems.push(size + " edit reads the unrelated parameter " + reads.unrelatedCalls + " times");
                }
            }
            const timings = {
                datasets: ["opening"], parameters: ["edit", "back"], atoms: ["opening", "edit", "back"]
            }[data.tag] ?? [];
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

        function atomLayout(reference, project, authored, count = authored.length) {
            const numbers = [];
            for (const row of authored)
                numbers.push(row[2], row[3], row[4], row[6]);
            const types = Array.from(project.currentStructure.atomTypes).concat(authored.map(row => row[1]));
            const expected = reference.positions(authored.map(row => row[0]), numbers, types, count);
            verify(expected.length === 9 && expected.every(cell => Number.isFinite(cell.x) && cell.width > 0),
                "Exact authored texts and real font metrics supply all nine columns");
            return expected;
        }

        function atomColumnItems(owner, firstDataCell) {
            const holder = Render.descendants(owner).find(item =>
                item.children?.length === 9 && firstDataCell(item.children[1]));
            return Array.from(holder?.children ?? []);
        }

        function drawnAtomColumns(item, table, firstDataCell) {
            if (!Ui.rendered(item))
                return null;
            const viewport = frames.target.contentItem;
            // A whole glyph run can be readable before the folding group exposes
            // the padding around it. Compact tables still compare every logical column.
            const readable = Render.texts(item).some(label => {
                const ink = Render.glyphInk(label, viewport, metrics, Probe.plainText(label.text), true);
                if (!ink?.paints)
                    return false;
                const {natural, visible} = ink;
                return visible.left <= natural.x + 0.01 && visible.right >= natural.x + natural.width - 0.01
                    && visible.top <= natural.y + 0.01 && visible.bottom >= natural.y + natural.height - 0.01;
            });
            if (!readable)
                return null;
            return atomColumnItems(item, firstDataCell).map(cell =>
                ({x: cell.mapToItem(table, 0, 0).x, width: cell.width}));
        }

        function assertAtomTypeInk(table) {
            const row = table.itemAtIndex(0);
            const line = Ui.find(row, "atomSite.icon.0", true);
            const caret = Ui.find(row, "atomSite.typeArrow.0", true);
            const type = Ui.find(row, "atomSite.typeSymbol.0", true);
            const atomGlyph = EaStyle.Fonts.icon(ParameterNames.categoryIcon("atom_site", "")).text;
            const symbol = Render.texts(line).find(item => item.text === "La");
            const icon = Render.texts(line).find(item => item.text === atomGlyph);
            verify(type && symbol && icon && caret, "The Type column draws the authored symbol, atom glyph and caret");
            for (const text of [symbol, icon, caret]) {
                const ink = Render.glyphInk(text, type.parent, metrics, text.text);
                verify(ink?.paints && ink.visible.left <= ink.natural.x + 1
                    && ink.visible.right >= ink.natural.x + ink.natural.width - 1,
                    "The Type symbol and both glyphs fit wholly inside their column");
            }
        }

        function matchesAtoms(drawn, expected) {
            return drawn.every(row => row.length === expected.length && row.every((cell, index) =>
                Math.abs(cell.x - expected[index].x) < 1 && Math.abs(cell.width - expected[index].width) < 1));
        }

        function assertAtomColumns(drawn, expected, action, earlier = expected) {
            verify(matchesAtoms(drawn, expected) || matchesAtoms(drawn, earlier),
                action + " places every heading and cell less than one pixel from exact text geometry. Drawn "
                + JSON.stringify(drawn) + " expected " + JSON.stringify(expected));
        }

        function watchAtoms(table, changed) {
            const first = [null, null];
            let captureRest = false;
            let rest = null;
            let number = 0;
            const read = () => {
                ++number;
                if (!table.onScreen || !table.drawn || !changed() || (!captureRest && first.every(Boolean)))
                    return;
                const header = drawnAtomColumns(table.headerItem, table, cell => cell.uid === "atom_site.id");
                const row = drawnAtomColumns(table.itemAtIndex(0), table, cell => cell.objectName === "atomSite.label.0");
                if (header && first[0] === null)
                    first[0] = {number, columns: header};
                if (row && first[1] === null)
                    first[1] = {number, columns: row};
                if (captureRest && rest === null && header && row && table.laidOut && idle(table) && !Session.project.calculating)
                    rest = [header, row];
            };
            frames.target.frameSwapped.connect(read);
            return {
                first: () => first.every(Boolean) ? first : null,
                captureRest: () => { captureRest = true; },
                rest: () => rest,
                close: () => frames.target.frameSwapped.disconnect(read)
            };
        }

        function finishAtomLayout(table, watch, frame, started, expected, action, earlier = expected) {
            try {
                const finished = settled(table, frame, started, action, () => watch.first() !== null);
                const first = watch.first();
                verify(first !== null, action + " draws the header and first row for the authored state");
                const [header, row] = first;
                if (header.number === row.number) {
                    assertAtomColumns([header.columns, row.columns], expected, action + " on their shared first frame", earlier);
                } else {
                    assertAtomColumns([header.columns], expected, action + " on the header's first exposed frame", earlier);
                    assertAtomColumns([row.columns], expected, action + " on the row's first exposed frame", earlier);
                }
                verify(!finished.unsettled, action + " reaches a resting frame");
                watch.captureRest();
                tryVerify(() => {
                    frames.target.update();
                    return watch.rest() !== null;
                }, 2000, action + " draws a resting frame showing both the header and the first row");
                assertAtomColumns(watch.rest(), expected, action + " at rest");
            } finally {
                watch.close();
            }
        }

        function openAtomLayout(data, project, expected) {
            let watch = null;
            const shown = openTable(data, data.count, project, table => {
                watch = watchAtoms(table, () => table.count === data.count);
            });
            finishAtomLayout(shown.table, watch, shown.frame, shown.started, expected, "Opening Atom sites");
            assertAtomTypeInk(shown.table);
            return shown;
        }

        function changeAtomLayout(table, change, ready, expected, action, earlier = expected) {
            const watch = watchAtoms(table, ready);
            const frame = frames.count;
            Work.begin();
            const started = Date.now();
            change();
            finishAtomLayout(table, watch, frame, started, expected, action, earlier);
        }

        function test_atom_geometry_data() {
            return [
                {tag: "roomy", width: 1150, count: 120},
                {tag: "compact", width: 520, count: 600}
            ];
        }
        function test_atom_geometry(data) {
            const authored = atomRows(data.count);
            const project = openProject("atoms", data.count);
            const oracle = createTemporaryObject(exactAtomColumns, surface, {width: data.width});
            const shape = {tag: "atoms", component: atoms, table: "atomSites.list", width: data.width, count: data.count};
            let expected = atomLayout(oracle, project, authored);
            let shown = openAtomLayout(shape, project, expected);

            if (data.tag === "roomy") {
                const widest = data.count / 2;
                // The old maximum remains in the same layout after deletion. A new
                // source uses the remaining rows, which must make a different width.
                shape.count -= 1;
                const held = atomLayout(oracle, project, authored, shape.count);
                const removed = authored.splice(widest, 1)[0];
                compare(removed[0], largestAtomName, "The removed site has the uniquely widest name");
                changeAtomLayout(shown.table, () => compare(project.currentStructure.atomSites.remove(widest), "",
                    "The production row operation removes the widest site"),
                    () => shown.table.count === shape.count, held, "Deleting the widest site");
                expected = atomLayout(oracle, project, authored);
                verify(held[1].width > expected[1].width + 1,
                    "Removing the longest name makes a different first layout");
                shown.shell.destroy();
                verify(Work.install(project, "atoms", shape.count, project.currentStructure, project.currentExperiment),
                    "A fresh source contains the remaining authored sites");
                shown = openAtomLayout(shape, project, expected);

                const rename = label => verify(project.currentStructure.atomSites.setText(0, "label", label),
                    "The production row operation confirms the new atom name");
                const labelShown = label => Ui.find(shown.table.itemAtIndex(0), "atomSite.label.0", true)?.value === label;
                const earlier = expected;
                authored[0][0] = renamedWideAtom;
                expected = atomLayout(oracle, project, authored);
                verify(expected[1].width > earlier[1].width + 1, "The wider name needs additional real font room");
                changeAtomLayout(shown.table, () => rename(renamedWideAtom), () => labelShown(renamedWideAtom),
                    expected, "Widening a site's name", earlier);

                authored[0][0] = "La";
                changeAtomLayout(shown.table, () => rename("La"), () => labelShown("La"), expected,
                    "Shortening the site's name in its existing layout");
                const shorter = atomLayout(oracle, project, authored);
                verify(expected[1].width > shorter[1].width + 1, "The shorter text reduces the next first layout");
                shown.shell.destroy();
                verify(Work.install(project, "atoms", shape.count, project.currentStructure, project.currentExperiment),
                    "A fresh source contains the confirmed shorter name");
                expected = shorter;
                shown = openAtomLayout(shape, project, expected);
            }

            const bigger = EaStyle.Sizes.fontPixelSize + 4;
            const watch = watchAtoms(shown.table, () =>
                Ui.find(shown.table.itemAtIndex(0), "atomSite.label.0", true)?.font.pixelSize === bigger);
            const frame = frames.count;
            Work.begin();
            const started = Date.now();
            largerFont = bigger;
            tryCompare(EaStyle.Sizes, "fontPixelSize", bigger, 1000, "The test changes the real table font size");
            const atNewSize = atomLayout(oracle, project, authored);
            verify(!matchesAtoms([expected], atNewSize), "The font change requires different exact column geometry");
            finishAtomLayout(shown.table, watch, frame, started, atNewSize, "Changing the table font");
            assertAtomTypeInk(shown.table);
            shown.shell.destroy();
        }

        function test_atom_width_store_work_data() {
            return [{tag: "120 sites", count: 120}, {tag: "600 sites", count: 600}];
        }

        function test_atom_width_store_work(data) {
            // The row number and Remove have no site text to measure.
            const columns = ["label", "typeSymbol", "fractX", "fractY", "fractZ", "wyckoffName", "occupancy"];
            const count = data.count;
            const project = openProject("atoms", count);
            const sites = project.currentStructure.atomSites;
            const widths = sites.widths;
            verify(widths && typeof widths.rowsRead === "function" && typeof widths.textsMeasured === "function",
                "The Atom sites model exposes its width-store counts");
            const sample = () => ({reads: widths.rowsRead(), measured: widths.textsMeasured(), revision: widths.revision});
            let before = sample();
            compare(before.reads, 0, "Loading the project does not read site texts for the table");
            compare(before.measured, 0, "Loading the project does not measure site texts for the table");
            const check = (result, action, reads, invalidatesWidths, leastMeasured = reads, typeLookups = 0) => {
                const after = sample();
                const read = after.reads - before.reads;
                const measured = after.measured - before.measured;
                console.log("ATOM_WIDTH_STORE " + JSON.stringify({count, action, before, after}));
                verify(!result.unsettled, action + " reaches a settled usable frame");
                verify(read >= reads && read <= reads + typeLookups,
                    action + " reads " + reads + " needed site-column texts and at most " + typeLookups
                    + " lookups of the widest type, got " + read);
                verify(measured >= leastMeasured && measured <= reads,
                    action + " measures between " + leastMeasured + " and " + reads + " texts, got " + measured);
                if (invalidatesWidths)
                    verify(after.revision > before.revision, action + " publishes the row change to the width store");
                else
                    compare(after.revision, before.revision, action + " leaves the row revision alone");
                before = after;
            };

            const shown = openTable({tag: "atoms", component: atoms, table: "atomSites.list"}, count, project);
            const table = shown.table;
            try {
                compare(table.sourceModel.widths, widths, "The drawn table uses the same store sampled before opening");
                const widthsSettled = () => !table.numbersStale && !table.widthsDue;
                // Every label is unique. The other columns can reuse a measurement for equal texts.
                const allTexts = count * columns.length;
                const leastMeasured = count + columns.length - 1;
                check(settled(table, shown.frame, shown.started, "Opening Atom sites", () =>
                    table.count === count && widthsSettled()), "Opening Atom sites", allTexts, false, leastMeasured, 2);

                const cell = column => Ui.find(table.itemAtIndex(0), "atomSite." + column + ".0", true);
                compare(cell("fractX")?.text, "0", "The first authored site starts at x = 0");
                const letter = sites.text(0, "wyckoffLetter");
                const type = sites.text(0, "typeSymbol");
                compare(letter, "a", "The authored P1 structure has a single Wyckoff position");
                check(editValue(table, cell("fractX"), "0.125", "Editing one site's x", () =>
                    cell("fractX")?.text === "0.125" && table.count === count && widthsSettled()),
                    "Editing one site's x", 1, true);
                compare(sites.text(0, "wyckoffLetter"), letter, "Editing x leaves the site's Wyckoff position unchanged");
                compare(sites.text(0, "typeSymbol"), type, "The coordinate edit leaves Type unchanged and reads only x");

                const act = (action, change, ready, reads, invalidatesWidths, minimum = reads, typeLookups = 0) => {
                    const frame = frames.count;
                    Work.begin();
                    const started = Date.now();
                    change();
                    check(settled(table, frame, started, action, () => ready() && widthsSettled()),
                        action, reads, invalidatesWidths, minimum, typeLookups);
                };
                act("Renaming one site", () => verify(sites.setText(0, "label", "La_renamed"), "The site accepts its new label"),
                    () => cell("label")?.value === "La_renamed", 1, true);
                act("Adding one site", () => compare(sites.append(), "", "The structure accepts another site"),
                    () => table.count === count + 1, columns.length, true, columns.length, 2);
                compare(sites.text(count / 2, "label"), largestAtomName, "The deletion targets the widest site name");
                act("Deleting the widest site", () => compare(sites.remove(count / 2), "", "The structure removes the site"),
                    () => table.count === count, 0, false);
                check(leaveAndReturn(table, "Leaving and returning to Atom sites", widthsSettled),
                    "Leaving and returning to Atom sites", 0, false);

                const original = EaStyle.Sizes.fontPixelSize;
                const bigger = original + 4;
                act("Using a new font size", () => { largerFont = bigger; },
                    () => cell("label")?.font.pixelSize === bigger, allTexts, false, leastMeasured, 2);
                act("Returning to the previous font size", () => { largerFont = 0; },
                    () => cell("label")?.font.pixelSize === original, 0, false, 0, 2);
            } finally {
                shown.shell.destroy();
            }
        }

        function test_atom_name_width_quiet_period_data() {
            return [{tag: "return-keeps-focus"}, {tag: "second-change-restarts-quiet"}, {tag: "page-return-while-pending"}];
        }

        function test_atom_name_width_quiet_period(data) {
            const quiet = 1000;
            const shape = {tag: "atoms", component: atoms, table: "atomSites.list", count: 6};
            const project = openProject("atoms", shape.count);
            const sites = project.currentStructure.atomSites;
            const shown = openTable(shape, shape.count, project);
            const table = shown.table;
            const clock = () => Work.monotonicMilliseconds();
            const label = () => Ui.find(table.itemAtIndex(0), "atomSite.label.0", true);
            const header = () => atomColumnItems(table.headerItem, cell => cell.uid === "atom_site.id")[1];
            const ready = () => !table.numbersStale && !table.widthsDue && label() && header();
            const before = settled(table, shown.frame, shown.started, "Opening the six-site timing fixture", ready);
            verify(!before.unsettled && table.count === shape.count, "The six authored sites start with a resting layout");
            const startWidth = label().width;
            const startReads = sites.widths.rowsRead();
            const oldName = sites.text(0, "label");
            const firstName = renamedWideAtom;
            const finalName = data.tag === "second-change-restarts-quiet" ? firstName + "WWWWWW" : firstName;
            let lastName = oldName;
            const changes = [];
            const painted = [];
            const onChange = () => {
                const name = sites.text(0, "label");
                if (name !== lastName) {
                    changes.push({name, at: clock()});
                    lastName = name;
                }
            };
            const onFrame = () => {
                const field = label();
                const title = header();
                if (!rowDrawn(table, 0) || !field || !Ui.rendered(title))
                    return;
                painted.push({at: clock(), label: field.width, title: title.width, reads: sites.widths.rowsRead()});
            };
            const advanceTo = at => tryVerify(() => {
                frames.target.update();
                return clock() >= at;
            }, 2000, "The test reaches the intended point in the quiet interval");

            sites.dataChanged.connect(onChange);
            frames.target.frameSwapped.connect(onFrame);
            try {
                let returnedAt = null;
                if (data.tag === "return-keeps-focus") {
                    const field = label();
                    Ui.clickDrawn(test, frames.target, field);
                    verify(field.activeFocus && SettingsProof.type(field, firstName), "The longer draft is typed in the real name field");
                    advanceTo(clock() + quiet);
                    compare(changes.length, 0, "An unconfirmed draft has not changed the row");
                    compare(label().width, startWidth, "The draft has not widened the table");
                    verify(SettingsProof.key(field, Qt.Key_Return), "Return commits the authored name in the real field");
                    verify(label().activeFocus, "The committed field still has the keyboard");
                } else {
                    verify(sites.setText(0, "label", firstName), "The row accepts its first longer name");
                    compare(changes.length, 1, "The first changed value reaches the model");
                    if (data.tag === "second-change-restarts-quiet") {
                        advanceTo(changes[0].at + 600);
                        verify(sites.setText(0, "label", finalName), "The same row accepts a second longer name");
                        compare(changes.length, 2, "Both changed values reach the same model row");
                        verify(changes[1].at - changes[0].at < quiet, "The second edit arrived while the first width was pending");
                    } else {
                        pages.currentIndex = 1;
                        frames.target.update();
                        verify(waitForRendering(frames.target.contentItem) && !table.onScreen,
                            "A frame shows the other page while the new width waits");
                        returnedAt = clock();
                        pages.currentIndex = 0;
                    }
                }

                compare(changes.map(change => change.name), data.tag === "second-change-restarts-quiet"
                    ? [firstName, finalName] : [finalName], "The clock starts at the real row publications");
                const due = changes[changes.length - 1].at + quiet;
                const grown = () => painted.find(frame => frame.label > startWidth || frame.title > startWidth || frame.reads > startReads);
                tryVerify(() => {
                    frames.target.update();
                    return grown() !== undefined;
                }, 10000, "The committed name gains room without further input");
                const firstGrowth = grown();
                verify(firstGrowth.at >= due, "The first width read or drawn growth waits a full second after the last row change. Got "
                    + (firstGrowth.at - due + quiet) + " ms");
                if (data.tag === "second-change-restarts-quiet")
                    verify(painted.some(frame => frame.at >= changes[0].at + quiet && frame.at < due),
                        "A drawn frame covers the interval after the original deadline and before the restarted one");
                if (returnedAt !== null)
                    verify(painted.some(frame => frame.at >= returnedAt && frame.at < due),
                        "The original table is actually drawn again before its pending width is due");

                const fullName = () => {
                    const field = label();
                    if (!field || field.width <= startWidth || field.text !== finalName) return false;
                    const ink = Render.glyphInk(field, frames.target.contentItem, metrics, finalName);
                    return ink?.paints && ink.visible.left <= ink.natural.x + 0.01
                        && ink.visible.right >= ink.natural.x + ink.natural.width - 0.01;
                };
                const rest = settled(table, frames.count, Date.now(), "Showing the whole committed name", () => ready() && fullName());
                verify(!rest.unsettled && Math.abs(header().width - label().width) < 1,
                    "The whole authored name is drawn under its aligned heading at rest");
                if (data.tag === "return-keeps-focus")
                    verify(label().activeFocus, "The new width is drawn with the keyboard still in the name field");
            } finally {
                frames.target.frameSwapped.disconnect(onFrame);
                sites.dataChanged.disconnect(onChange);
                shown.shell.destroy();
            }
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
