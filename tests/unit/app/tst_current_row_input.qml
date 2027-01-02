// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Window
import QtTest
import "ExampleProjects.js" as Examples
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "../../fixtures/current_row_style/reference.js" as RowStyle
import "RenderedTable.js" as Render
import "CurrentRowColumns.js" as Columns
import "UiInteraction.js" as Ui

Item {
    id: surface
    width: 1200
    height: 1000
    ListModel {
        id: authored
        dynamicRoles: true
    }
    Component {
        id: makeStructuresGroup
        StructuresGroup {}
    }
    Component {
        id: makeAtomSitesGroup
        AtomSitesGroup {}
    }
    Component {
        id: makeAtomSiteAdpGroup
        AtomSiteAdpGroup {}
    }
    Component {
        id: makeStructurePage
        StructurePage {
            anchors.fill: parent
            current: true
        }
    }
    Component {
        id: makeExperimentsGroup
        ExperimentsGroup {}
    }
    Component {
        id: makeLinkedStructureGroup
        LinkedStructureGroup {}
    }
    Component {
        id: makePreferredOrientationGroup
        PreferredOrientationGroup {}
    }
    Component {
        id: makeBackgroundGroup
        BackgroundGroup {}
    }
    Component {
        id: makeExcludedRegionsGroup
        ExcludedRegionsGroup {}
    }
    Component {
        id: makeMeasuredRangeGroup
        MeasuredRangeGroup {}
    }
    Component {
        id: makeReflectionsGroup
        ReflectionsGroup {}
    }
    Component {
        id: makeParametersGroup
        ParametersGroup {}
    }
    Component {
        id: makeJointFitGroup
        JointFitGroup {}
    }
    Component {
        id: makeAliasesGroup
        AliasesGroup {}
    }
    Component {
        id: makeConstraintsGroup
        ConstraintsGroup {}
    }
    Component {
        id: makeFitStartGroup
        FitStartGroup {}
    }
    Component {
        id: makeSequentialExtractGroup
        SequentialExtractGroup {}
    }
    Component {
        id: makeExamplesGroup
        ExamplesGroup {}
    }
    Component {
        id: makeRecentProjectsGroup
        RecentProjectsGroup {}
    }
    Component {
        id: makeAboutDialog
        AboutDialog {}
    }
    Component {
        id: makeWarningsDialog
        WarningsDialog {}
    }
    Component {
        id: makeFitResultsDialog
        FitResultsDialog {}
    }
    Component {
        id: makeReportTable
        ReportTable {}
    }
    Component {
        id: makeSingleCrystalTable
        SingleCrystalTable {}
    }
    Component {
        id: makeGeneratedGroup
        GeneratedGroup {}
    }
    Component {
        id: rowHoverWitness
        HoverHandler {
            target: null
            acceptedDevices: PointerDevice.Mouse
        }
    }
    TestCase {
        id: test
        name: "CurrentRowInput"
        when: windowShown
        property var group
        property var table
        property int savedTheme
        property var savedHistory
        function initTestCase() {
            savedTheme = Style.Colors.theme;
            savedHistory = RecentProjects.settings.recent.slice();
            surface.Window.window.width = 1200;
            surface.Window.window.height = 1000;
        }
        function cleanup() {
            if (group) {
                if (typeof group.close === "function")
                    group.close();
                group.destroy();
            }
            group = null;
            table = null;
            Session.closeProject();
            RecentProjects.settings.recent = savedHistory;
            RecentProjects.refresh();
            Style.Colors.theme = savedTheme;
        }
        function definitions() {
            return JSON.parse(SettingsProof.text(Qt.resolvedUrl("../../fixtures/current_row_input/"), "catalogue.json"));
        }
        function factory(type) {
            const factories = ({
                    GeneratedGroup: makeGeneratedGroup,
                    StructuresGroup: makeStructuresGroup,
                    AtomSitesGroup: makeAtomSitesGroup,
                    AtomSiteAdpGroup: makeAtomSiteAdpGroup,
                    ExperimentsGroup: makeExperimentsGroup,
                    LinkedStructureGroup: makeLinkedStructureGroup,
                    PreferredOrientationGroup: makePreferredOrientationGroup,
                    BackgroundGroup: makeBackgroundGroup,
                    ExcludedRegionsGroup: makeExcludedRegionsGroup,
                    MeasuredRangeGroup: makeMeasuredRangeGroup,
                    ReflectionsGroup: makeReflectionsGroup,
                    ParametersGroup: makeParametersGroup,
                    JointFitGroup: makeJointFitGroup,
                    AliasesGroup: makeAliasesGroup,
                    ConstraintsGroup: makeConstraintsGroup,
                    FitStartGroup: makeFitStartGroup,
                    SequentialExtractGroup: makeSequentialExtractGroup,
                    ExamplesGroup: makeExamplesGroup,
                    RecentProjectsGroup: makeRecentProjectsGroup,
                    AboutDialog: makeAboutDialog,
                    WarningsDialog: makeWarningsDialog,
                    FitResultsDialog: makeFitResultsDialog,
                    ReportTable: makeReportTable,
                    SingleCrystalTable: makeSingleCrystalTable
                });
            return factories[type];
        }
        function prepare(data) {
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            if (data.table === "scatteringLengths.list") {
                const root = SettingsProof.copyProject(Examples.fixtureSource("pd-neut-cwl_cosio-d20"));
                const path = "structures/cosio.edi";
                const source = SettingsProof.text(root, path);
                verify(source.length > 0 && !source.includes("_scattering_length.type_symbol"),
                       "The CoSiO fixture starts with a readable structure and no overrides");
                verify(SettingsProof.write(root, path, source +
                    "\n\nloop_\n_scattering_length.type_symbol\n_scattering_length.length_fm\nCo 2.49\nO 5.803\n"),
                    "The saved CoSiO input has two real scattering-length overrides");
                verify(Session.openProject(root), "The saved CoSiO project opens normally");
                group = makeStructurePage.createObject(surface);
                verify(group && waitForPolish(group), "The production Structure sidebar finishes layout");
                group.showSidebarTab(true);
                let pane, category;
                tryVerify(() => {
                    pane = group.displayedSidebarItem;
                    category = pane?.objectName === "sideBar.content.extras"
                        ? findChild(pane, "group.scattering_length") : null;
                    return category && category.shown;
                }, 3000, "The selected Extra pane owns the Scattering lengths group");
                category.collapsed = false;
                tryVerify(() => {
                    table = findChild(category, data.table);
                    return table && table.count === 2 && !category.folding && inWindow(table);
                }, 3000, "The expanded production table exposes both loaded overrides");
                table.positionViewAtIndex(0, ListView.Beginning);
                table.forceLayout();
                verify(waitForPolish(table), "Both production rows finish layout before input");
                // The second pane starts at x=0 before the view places its items.
                // Wait for that layout and for the viewport to slide to the measured pane.
                tryVerify(() => {
                    const viewport = pane.parent?.parent;
                    return viewport && pane.x > 0 && Math.abs(pane.mapToItem(viewport, 0, 0).x) < 1;
                }, 3000, "The selected Extra pane is aligned with its viewport before row input");
                surface.Window.window.update();
                verify(waitForRendering(surface), "The expanded Extra pane renders before input");
                return;
            }
            if (data.type === "SingleCrystalTable") {
                const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("sc-neut-cwl_tb2ti2o7-heidi_basic/project"));
                verify(Session.openProject(root), "Single-crystal row input uses the actual loaded reflection model");
            } else {
                const example = "pd-neut-cwl_cosio-d20";
                verify(Examples.fixture(Session, example), "Real input uses a loaded scientific project");

            }
            const project = Session.project, structure = project.currentStructure, experiment = project.currentExperiment;
            if (data.table === "structures.list" || data.table === "linkedStructure.list")
                verify(project.duplicateStructure(), "Selection has distinct real structure identities");
            if (data.table === "experiments.list" || data.table === "jointFit.list")
                verify(project.duplicateExperiment(), "Selection has distinct real experiment identities");
            const seed = data.table === "excludedRegions.list" ? experiment.excludedRegions : data.table === "aliases.list" ? project.analysis.aliases : data.table === "constraints.list" ? project.analysis.constraints : data.table === "linkedStructure.list" ? experiment.linkedStructures : data.table === "preferredOrientation.list" ? experiment.preferredOrientation : null;
            if (seed) {
                if (data.table === "preferredOrientation.list") {
                    if (!seed.count)
                        seed.append();
                } else
                    for (let i = 0; seed.count < 2 && i < 2; ++i)
                        seed.append();
            }
            if (data.table === "background.terms") {
                experiment.backgroundType = "polynomial";
                experiment.backgroundTerms.append();
                experiment.backgroundTerms.append();
            }
            if (data.table === "recentProjects.list") {
                RecentProjects.settings.recent = ["/missing/selection-first", "/missing/selection-second"];
                RecentProjects.refresh();
            }
            const props = {
                width: 1100
            };
            if (data.owner)
                props[data.owner] = data.owner === "project" ? project : data.owner === "structure" ? structure : data.owner === "experiment" ? experiment : project.analysis;
            if (data.type === "ParametersGroup")
                props.tableViewportHeight = 700;
            if (data.type === "ReportTable") {
                props.height = 240;
                props.columns = ["Name", "Value"];
                props.rows = [["First", "1.25"], ["Second", "7.5"]];
            }
            if (data.type === "GeneratedGroup") {
                props.source = structure.text;
                props.categoryId = "atom_site";
            }
            group = factory(data.type).createObject(surface, props);
            verify(group !== null, "The inventory instantiates each actual production table owner");
            if (typeof group.collapsed === "boolean")
                group.collapsed = false;
            if (typeof group.open === "function")
                group.open();
            if (data.type === "AboutDialog") {
                tryCompare(group, "opened", true, 2000, "About finishes opening before its licences are shown");
                const licenses = findChild(group, "about.thirdPartyPopup");
                licenses.open();
                tryCompare(licenses, "opened", true, 2000, "The licences popup finishes opening before table input");
            }
            verify(waitForPolish(surface), "Every real table completes layout before input");
            table = group.objectName === data.table ? group : findChild(group, data.table);
            if (data.type === "AboutDialog" && !table)
                table = Render.descendants(group.contentItem).find(item => item.sourceModel !== undefined && item.count > 1);
            if (data.type === "ReportTable")
                table = Render.descendants(group).find(item => typeof item.itemAtIndex === "function" && item.count > 1);
            verify(table !== null && table !== undefined, "The closed table inventory reaches its real ListView");
            authored.clear();
            if (["reflections.list", "fitStart.list", "sequentialExtract.list", "warnings.list"].includes(data.table)) {
                // Independently authored read-only rows exercise production delegates and input.
                for (let i = 0; i < 2; ++i)
                    authored.append({
                        id: "row" + i,
                        hkl: "(" + (i + 1) + " 0 1)",
                        fSquaredCalc: 100 + i,
                        indexH: i + 1,
                        indexK: 0,
                        indexL: 1,
                        dSpacing: 2.5 + i,
                        position: 20 + i,
                        intensity: 100 + i,
                        fSquared: 100 + i,
                        startValue: 3.25 + i,
                        startUncertainty: 0.01,
                        target: "diffrn.ambient_temperature",
                        pattern: "TEMP ([0-9.]+)",
                        required: true,
                        text: "Selection warning " + i,
                        message: "Selection warning " + i,
                        kind: "warning",
                        severity: "warning"
                    });
                table.sourceModel = authored;
            }
            if (data.type === "FitResultsDialog") {
                group.close();
                group.destroy();
                group = null;
                const location = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/fit_tables/five"));
                verify(Session.openProject(location), "Passive result rows come from an independent saved fit");
                group = makeFitResultsDialog.createObject(surface);
                group.open();
                verify(waitForPolish(surface), "The saved fit tables lay out before passive input");
                table = findChild(group, data.table);
            }
            if (group.opened !== undefined)
                tryCompare(group, "opened", true, 2000, "The dialog finishes opening before its rows receive input");
            verify(table.count > 0, "Each table has actual visible rows; an empty inventory is not evidence");
            table.positionViewAtIndex(0, ListView.Beginning);
            if (typeof group.collapsed === "boolean" && group.titleArea)
                tryVerify(() => Math.abs(group.height - (group.titleArea.height + group.spacing + group.contentHeight + group.bottomPadding)) < 0.5, 1500, "A collapsed production group fully expands before its table receives input");
            table.forceLayout();
            verify(waitForPolish(table), "The first production delegates materialize before the click");
        }
        function cellAt(row, column, preferPopup) {
            const cell = Render.cells(table.itemAtIndex(row))[column];
            return preferPopup ? Render.descendants(cell).find(item => item.popup && item.enabled) || cell : cell;
        }
        function editCell(data, row, column, preferPopup) {
            const name = data.editControls?.[column];
            return name ? Ui.find(table.itemAtIndex(row), name + "." + row, true) : cellAt(row, column, preferPopup);
        }
        function verifyEditorColumn(data, column, editor) {
            if (data.editControls?.[column]) {
                const heading = data.editHeaders?.[column];
                verify(heading, "Each named editor declares its expected header independently of its position");
                compare(Columns.namedError(table, editor, heading), "", "The editor appears in its own rendered column");
            }
        }
        function numberInput(cell) {
            return Render.descendants(cell).find(item => item.popupOpen !== undefined && item.item && item.editText !== undefined);
        }
        function hasTextCursor(item) {
            return item.activeFocus && item.readOnly === false && item.cursorVisible === true
                && item.cursorRectangle && item.cursorRectangle.width > 0 && item.cursorRectangle.height > 0;
        }
        function inWindow(item) {
            return item && item.parent && item.Window.window && item.visible;
        }
        function inputTarget(lookup, passive) {
            tryVerify(() => inWindow(lookup()), 2000, "The current delegate is attached before scrolling");
            Ui.scrollIntoView(lookup());
            const ready = item => inWindow(item) && (item.enabled || passive) && Ui.clickPoint(item) !== null;
            tryVerify(() => ready(lookup()), 2000, "The current input delegate is visible in a window and exposed");
            const item = lookup();
            verify(ready(item), "The resolved input delegate is still attached before input");
            return item;
        }
        function click(lookup, passive) {
            const cell = inputTarget(lookup, passive);
            const point = Ui.clickPoint(cell);
            const receiver = cell.Window.window.contentItem;
            const at = cell.mapToItem(receiver, point.x, point.y);
            let delay = 0;
            for (let p = cell.parent; p; p = p.parent)
                if (typeof p.pressDelay === "number")
                    delay = Math.max(delay, p.pressDelay + 1);
            // The press can replace a delegate before QtTest sends the release.
            mouseClick(receiver, at.x, at.y, Qt.LeftButton, Qt.NoModifier, delay);
        }
        function bars() {
            return Render.descendants(table).filter(item => item.objectName === "currentRowBar" && item.visible && item.opacity > 0);
        }
        function markedBar(index) {
            tryCompare(table, "markerRow", index, 1500, "Any clicked cell or keyboard move makes exactly its row current");
            table.forceLayout();
            const root = table.Window.window.contentItem;
            table.Window.window.update();
            verify(waitForRendering(root), "Selection is observed after a real rendered frame");
            tryVerify(() => bars().length === 1 && Math.abs(bars()[0].mapToItem(table, 0, 0).y - table.itemAtIndex(index).mapToItem(table, 0, 0).y) < 0.5, 1500, "Exactly one visible marker follows the current row");
        }
        function marked(index) {
            markedBar(index);
            tryVerify(() => {
                const number = Render.descendants(table.itemAtIndex(index)).find(item => item.marksCurrentRow === true);
                return number && number.font && number.font.bold && String(number.color) === String(Style.Colors.themeAccent);
            }, 1500, "The current row number finishes its colour transition to the exact bold accent");
            for (let i = 0; i < Math.min(table.count, 2); ++i) {
                const row = table.itemAtIndex(i);
                verify(row !== null, "Both independent row witnesses stay materialized");
                const number = Render.descendants(row).find(item => item.marksCurrentRow === true);
                verify(number && number.font, "The actual production row number is observable");
                compare(number.font.bold, i === index, "Exactly the current row number is bold");
                compare(String(number.color) === String(Style.Colors.themeAccent), i === index, "Exactly the current row number uses the accent colour");
            }
        }
        function rowPixel(index) {
            const window = table.Window.window;
            const root = window.contentItem;
            window.update();
            const row = table.itemAtIndex(index);
            const cells = Render.cells(row);
            if (cells.length < 2)
                return "";
            const left = cells[0].mapToItem(root, cells[0].width, 4);
            const right = cells[1].mapToItem(root, 0, 4);
            const at = {
                x: (left.x + right.x) / 2,
                y: left.y
            };
            return String(grabImage(root).pixel(Math.round(at.x), Math.round(at.y))).toLowerCase();
        }
        function ordinary(index, data) {
            const theme = data.dark ? "dark" : "light";
            return (index % 2 ? RowStyle.reference.even : RowStyle.reference.odd)[theme];
        }
        function leaveRows() {
            const window = table.Window.window;
            const root = window.contentItem;
            mouseMove(root, root.width - 2, root.height - 2);
            window.update();
            verify(waitForRendering(root), "The mouse leaves the actual table before its background is observed");
        }
        // The picture can stay one step of 255 too bright although every opacity is 1, until the window is drawn anew.
        function drawAnew() {
            const root = table.Window.window.contentItem;
            try {
                for (const opacity of [0.5, 1]) {
                    root.opacity = opacity;
                    table.Window.window.update();
                    verify(waitForRendering(root), "The whole window is drawn anew before the rows' colours are read");
                }
            } finally {
                root.opacity = 1;
            }
        }
        function withinOneStep(pixel, expected) {
            const channels = colour => [1, 3, 5].map(at => parseInt(colour.slice(at, at + 2), 16));
            const wanted = channels(expected);
            return channels(pixel).every((value, i) => Math.abs(value - wanted[i]) <= 1);
        }
        function noFill(data) {
            leaveRows();
            const rows = [0, Math.min(1, table.count - 1)];
            const before = {};
            try {
                for (const index of rows)
                    tryVerify(() => withinOneStep(before[index] = rowPixel(index), ordinary(index, data)), 1500, "The rows lose every other colour when the pointer leaves, before the window is drawn anew");
                drawAnew();
            } finally {
                console.log("ROW_BACKGROUND " + JSON.stringify({
                    table: data.table,
                    mode: data.mode,
                    dark: data.dark,
                    rows: rows.map(index => ({
                                index: index,
                                before: before[index],
                                pixel: rowPixel(index),
                                expected: ordinary(index, data),
                                base: String(table.itemAtIndex(index).color)
                            }))
                }));
            }
            for (let index = 0; index < Math.min(2, table.count); ++index)
                tryVerify(() => rowPixel(index) === ordinary(index, data), 1500, "Current, previous and editing rows draw only their independent alternating background when the pointer leaves");
        }
        function test_input_data() {
            const result = [];
            for (const row of definitions()) {
                const modes = row.passive ? ["passive"] : ["readonly", "keyboard", "background", "hover"].concat(row.editable.map(column => "editable" + column)).concat(row.textColumn === null ? [] : ["cursor"]);
                for (const dark of [false, true])
                    for (const mode of modes)
                        result.push(Object.assign({}, row, {
                            tag: row.table + "-" + mode + (dark ? "-dark" : "-light"),
                            dark: dark,
                            mode: mode
                        }));
            }
            return result;
        }
        function test_input(data) {
            prepare(data);
            for (let index = 0; index < Math.min(2, table.count); ++index) {
                const row = table.itemAtIndex(index);
                verify(row !== null, "The production row is laid out before checking its numeric cells");
                compare(Columns.numericErrors(table, row).join("; "), "",
                    "Every visible numeric cell is under its own column in " + data.table);
            }
            if (data.table === "structures.list" && data.mode === "cursor" && !data.dark) {
                const names = ["2104226", "1e5"];
                for (const [index, name] of names.entries()) {
                    const structure = Session.project.structures.item(index, "structure");
                    structure.name = name;
                    tryCompare(structure, "name", name, 2000, "The project accepts the authored structure name");
                    let cell;
                    tryVerify(() => (cell = findChild(table.itemAtIndex(index), "structures.name." + index)) !== null,
                        2000, "The structure name is displayed by the real Structures table");
                    for (const locked of [false, true]) {
                        cell.locked = locked;
                        tryVerify(() => cell.text === name && !cell.cut && inWindow(cell), 2000,
                            "The full authored name is drawn even when it resembles a number and cannot be edited: " + name);
                        compare(cell.readOnly, locked, "Both editability states are exercised by the real name cell");
                    }
                    cell.locked = false;
                }
            }
            if (data.passive) {
                if (data.rowMarker) {
                    verify(!table.selectable, "The read-only dialog table has no selectable rows");
                    click(() => table.itemAtIndex(1), true);
                    markedBar(1);
                    tryCompare(table, "activeFocus", true, 1500, "The clicked dialog table receives the next arrow key");
                    keyClick(Qt.Key_Up);
                    markedBar(0);
                    if (data.type === "FitResultsDialog") {
                        keyClick(Qt.Key_Down);
                        markedBar(1);
                        compare(table.selectedIndexes.length, 0, "Arrow keys only mark read-only fit results");
                    }
                    return;
                }
                for (const index of [0, 1]) {
                    const row = () => table.itemAtIndex(index);
                    const cells = () => Render.cells(row());
                    click(() => data.type === "ReportTable" ? row() : cells()[0] || Render.texts(row())[0], true);
                    table.forceActiveFocus();
                    keyClick(Qt.Key_Down);
                    compare(table.markerRow === undefined ? -1 : table.markerRow, -1, "A passive table remains without a current row after pointer and keyboard input");
                    compare(bars().length, 0, "A passive table draws no current-row marker");
                    verify(!cells().some(cell => cell.marksCurrentRow && cell.font.bold), "Passive rows acquire no bold current-row number");
                }
                return;
            }
            const target = table.count > 1 ? 1 : 0;
            if (data.mode === "cursor") {
                const column = data.textColumn;
                // The CoSiO fixture ties Co2's Biso to Co1. Use Co1 for the writable ADP cursor.
                const index = data.cursorRow ?? target;
                const lookup = () => editCell(data, index, column);
                const cell = inputTarget(lookup);
                verifyEditorColumn(data, column, cell);
                const number = numberInput(cell);
                click(lookup);
                const popup = number ? Ui.openedParameterPopup(this, number) : null;
                const input = popup ? Ui.parameterValue(this, number, popup) : lookup();
                tryVerify(() => Render.descendants(input).some(hasTextCursor), 1500,
                    "One click gives the editable field a text cursor without Tab or a second click");
                if (popup)
                    keyClick(Qt.Key_Escape);
                return;
            }
            if (data.mode === "background") {
                const column = data.textColumn === null ? 0 : data.textColumn;
                click(() => cellAt(target, column));
                noFill(data);
                return;
            }
            if (data.mode === "hover") {
                noFill(data);
                const row = inputTarget(() => table.itemAtIndex(target), true);
                const receiver = row.Window.window.contentItem;
                const at = row.mapToItem(receiver, 4, 4);
                const witness = rowHoverWitness.createObject(row);
                mouseMove(receiver, at.x, at.y);
                tryCompare(witness, "hovered", true, 1500, "The pointer reaches the actual row before its colour is checked");
                const theme = data.dark ? "dark" : "light";
                const expected = data.hoverTint === false ? ordinary(target, data) : RowStyle.reference.hover[theme];
                tryVerify(() => rowPixel(target) === expected, 1500, "The hovered row retains its declared background colour");
                witness.destroy();
                if (target)
                    tryVerify(() => rowPixel(0) === ordinary(0, data), 1500, "The row outside the mouse keeps its ordinary background after its colour transition");
                noFill(data);
                return;
            }
            if (data.mode === "keyboard") {
                click(() => cellAt(0, 0));
                if (data.table === "scatteringLengths.list") {
                    tryCompare(table, "markerRow", 0, 1500, "The first Scattering lengths row is current before Down");
                    tryCompare(table, "activeFocus", true, 1500, "The clicked Scattering lengths table receives the next arrow key");
                } else {
                    table.forceActiveFocus();
                }
                if (target) {
                    keyClick(Qt.Key_Down);
                    marked(1);
                    keyClick(Qt.Key_Up);
                    marked(0);
                } else {
                    keyClick(Qt.Key_Down);
                    keyClick(Qt.Key_Up);
                    marked(0);
                }
                return;
            }
            const editing = data.mode.startsWith("editable");
            const columns = editing ? [Number(data.mode.slice(8))] : [0];
            for (const column of columns) {
                if (target)
                    click(() => cellAt(0, 0));
                const lookup = () => editing ? editCell(data, target, column, true) : cellAt(target, column, true);
                const cell = editing ? inputTarget(lookup) : null;
                if (editing)
                    verifyEditorColumn(data, column, cell);
                const number = editing ? numberInput(cell) : null;
                const readOnlyPopup = editing && column === data.readOnlyPopupColumn;
                if (readOnlyPopup)
                    verify(number && number.readOnly, "The second ADP row exposes the tied Co2 parameter");
                click(lookup);
                if (number) {
                    const popup = Ui.openedParameterPopup(this, number);
                    const editor = Ui.parameterValue(this, number, popup);
                    verify(!number.activeFocus && Ui.exposed(editor), "The same click grants access to the popup editor without in-place focus");
                    if (readOnlyPopup)
                        compare(editor.readOnly, true, "The clicked Co2 parameter opens its own read-only Value field");
                    popup.close();
                } else if (editing) {
                    tryVerify(() => {
                        const current = lookup();
                        return current && (Render.descendants(current).some(item => item.activeFocus) || current.popup?.visible);
                    }, 1500, "The same click also begins editing or opens the real choice popup");
                    if (lookup()?.popup?.visible)
                        keyClick(Qt.Key_Escape);
                }
                compare(table.markerRow, target, "Mouse input moves the logical current-row line immediately without Tab or another input");
                marked(target);
                keyClick(Qt.Key_Escape);
            }
        }
    }
}
