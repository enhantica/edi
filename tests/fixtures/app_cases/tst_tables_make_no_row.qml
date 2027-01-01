// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Components as EaComponents

import edi.app

// Sidebar tables and a generated table name the texts of their columns (edi ADR-0105): the widths come from the model, as
// wide as the drawn cells ask for, and no row is made beside the view to measure them.
Item {
    id: root

    width: 700
    height: 600

    AtomSitesGroup {
        id: group
        width: 624
    }
    GeneratedGroup {
        id: generated
        y: 300
        width: 624
        categoryId: "excluded_region"
    }

    ParametersGroup {
        id: parameters
        y: 300
        width: 624
        visible: false
    }
    Component {
        id: parametersComponent
        ParametersGroup {
            width: 624
            project: Session.project
        }
    }
    Component {
        id: fitStartComponent
        FitStartGroup {
            width: 624
            analysis: Session.project?.analysis ?? null
        }
    }
    Component {
        id: momentsComponent
        AtomSiteMomentGroup {
            width: 624
            structure: Session.project?.currentStructure ?? null
        }
    }
    Component {
        id: measuredComponent
        MeasuredRangeGroup {
            width: 624
            experiment: Session.project?.currentExperiment ?? null
        }
    }
    Component {
        id: othersComponent
        Item {
            id: others
            property string only: ""
            width: 624
            height: 600
            AtomSiteMomentGroup {
                visible: others.only === "atomSiteMoments.list"
                width: 624
                structure: Session.project?.currentStructure ?? null
            }
            StructuresGroup {
                visible: others.only === "structures.list"
                width: 624
                project: Session.project
            }
            MeasuredRangeGroup {
                visible: others.only === "data.list"
                width: 624
                experiment: Session.project?.currentExperiment ?? null
            }
        }
    }
    // A name and a status, whose text can be named or left to the rows; `reads` counts the names read for the widths.
    Component {
        id: namedComponent
        DataTable {
            id: named
            property bool statusNamed: false
            property bool curved: false
            property int reads: 0
            width: 400
            columnKinds: ["index", "name", "text"].concat(curved ? ["number"] : [])
            columnTexts: ["", row => {
                    ++named.reads;
                    return namedRows.get(row).label;
                }, statusNamed ? "status" : ""]
            sourceModel: ListModel {
                id: namedRows
                Component.onCompleted: {
                    for (let row = 0; row < 40; ++row)
                        append({
                            label: `experiment ${row}`,
                            status: "converged"
                        });
                }
            }
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {}
                EaComponents.ListViewLabel {
                    text: "ID"
                }
                EaComponents.ListViewLabel {
                    text: "Exit reason"
                }
                EaComponents.ListViewLabel {
                    visible: named.curved
                    text: "Curve"
                }
            }
            delegate: TableRow {
                id: namedRow
                required property string label
                required property string status
                EaComponents.ListViewLabel {
                    text: namedRow.index + 1
                }
                EaComponents.ListViewLabel {
                    text: namedRow.label
                }
                EaComponents.ListViewLabel {
                    text: namedRow.status
                }
                EaComponents.ListViewLabel {
                    visible: named.curved
                    text: "0.5"
                }
            }
        }
    }

    // Tables made anew, each with the project's own rows.
    Component {
        id: sitesComponent
        AtomSitesGroup {
            width: 624
            structure: Session.project?.currentStructure ?? null
        }
    }
    Component {
        id: reflectionsComponent
        ReflectionsGroup {
            width: 624
            experiment: Session.project?.currentExperiment ?? null
        }
    }
    Component {
        id: cellAtomsComponent
        GeneratedGroup {
            width: 624
            categoryId: "expanded_atom_site"
            source: Session.project?.currentStructure.text ?? null
        }
    }
    TestCase {
        name: "TablesMakeNoRow"
        when: windowShown

        function init() {
            failOnWarning(/Binding loop/);
        }
        function cleanup() {
            group.structure = null;
            generated.source = null;
            parameters.project = null;
            parameters.visible = false;
            Session.closeProject();
        }
        function test_the_first_frame_is_the_layout_data() {
            return [
                {
                    tag: "atom sites",
                    component: sitesComponent,
                    list: "atomSites.list"
                },
                {
                    tag: "reflections",
                    component: reflectionsComponent,
                    list: "reflections.list"
                },
                {
                    tag: "atoms in the cell",
                    component: cellAtomsComponent,
                    list: "generated.expanded_atom_site.list"
                },
                {
                    tag: "parameters",
                    component: parametersComponent,
                    list: "parameters.list"
                },
                {
                    tag: "moments",
                    component: momentsComponent,
                    list: "atomSiteMoments.list",
                    project: "pd-neut-cwl_nio-d20_synthetic"
                },
                {
                    tag: "measured points",
                    component: measuredComponent,
                    list: "data.list"
                }
            ];
        }
        // Every painted frame that shows the table has its columns as they stay, the numbers of one kind equal.
        function test_the_first_frame_is_the_layout(data) {
            verify(Session.openProject(Qt.resolvedUrl(`../../../tests/fixtures/projects/${data.project ?? "pd-neut-cwl_ceb6-d20"}/project`)), Session.lastError);
            // The calculation brings the reflections and each structure's column, so a table is opened after it.
            tryVerify(() => Session.project.currentExperiment.reflections.count > 0 && Session.project.currentExperiment.pattern.componentNames.length > 0, 20000);
            wait(100);
            const holder = createTemporaryObject(data.component, root);
            const layouts = [];
            const note = () => {
                const table = holder.objectName === data.list ? holder : ItemLocator.findUnder(holder, data.list);
                if (!table || !table.drawn || !table.visible || !table.itemAtIndex(0))
                    return;
                const widths = Array.from(table.columnWidths);
                const layout = JSON.stringify(widths);
                if (!layouts.includes(layout))
                    layouts.push(layout);
                if (!table.kindFloors || Object.keys(table.columnSamples).length > 0)
                    return;
                const first = table.columnKinds.indexOf("value") >= 0 ? "value" : "number";
                const same = widths.filter((width, column) => table.columnKinds[column] === first && width > 1 && column !== table.fillerIndex);
                verify(same.every(width => width === same[0]), `equal ${first} columns: ${layout}`);
            };
            root.Window.window.afterRendering.connect(note);
            tryVerify(() => layouts.length > 0, 20000);
            wait(300);
            root.Window.window.afterRendering.disconnect(note);
            compare(layouts.length, 1, layouts.join(" then "));
        }
        // A shown table whose rows come later: in every painted frame the last number's room is its width without the
        // spare, never that of another frame.
        function test_rows_that_come_later_keep_the_spare_room() {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_ceb6-d20/project")), Session.lastError);
            const holder = createTemporaryObject(sitesComponent, root, {
                structure: null
            });
            const table = ItemLocator.findUnder(holder, "atomSites.list");
            table.width = 700;
            wait(100);
            const rooms = [];
            const note = () => {
                const row = table.itemAtIndex(0);
                if (!table.drawn || !row)
                    return;
                const cell = ItemLocator.findUnder(row, "atomSite.occupancy.0");
                const room = Math.round(cell.width - cell.rightPadding);
                if (!rooms.includes(room))
                    rooms.push(room);
            };
            root.Window.window.afterRendering.connect(note);
            holder.structure = Session.project.currentStructure;
            tryVerify(() => rooms.length > 0, 20000);
            wait(300);
            root.Window.window.afterRendering.disconnect(note);
            verify(table.fillerWidth > 20, `spare ${table.fillerWidth}`);
            compare(rooms.length, 1, rooms.join(" then "));
        }
        // A column that comes while the table shows (a structure's curve, with its calculation) has its width in the
        // next painted frame.
        function test_a_new_column_comes_with_its_width() {
            const table = createTemporaryObject(namedComponent, root, {
                statusNamed: true
            });
            tryVerify(() => table.drawn && !table.refitting && table.itemAtIndex(0) !== null);
            wait(100);
            const layouts = [];
            const note = () => {
                const layout = JSON.stringify(table.columnWidths);
                if (!layouts.includes(layout))
                    layouts.push(layout);
            };
            root.Window.window.afterRendering.connect(note);
            table.curved = true;
            verify(table.columnWidths.every(width => width !== -1), `widths at once: ${table.columnWidths}`);
            wait(300);
            root.Window.window.afterRendering.disconnect(note);
            compare(table.columnWidths.length, 4);
            compare(layouts.length, 1, layouts.join(" then "));
        }
        function test_one_column_without_a_text_reads_none_data() {
            return [
                {
                    tag: "one left to the rows",
                    statusNamed: false
                },
                {
                    tag: "all named",
                    statusNamed: true
                }
            ];
        }
        function test_one_column_without_a_text_reads_none(data) {
            const table = createTemporaryObject(namedComponent, root, {
                statusNamed: data.statusNamed
            });
            verify(table);
            tryVerify(() => table.drawn && !table.refitting && !table.measureRunning && table.contentWidths[1] > 0);
            compare(table.measureRun > 0, !data.statusNamed, "rows made to be measured");
            compare(table.reads > 0, data.statusNamed, `${table.reads} names read for the widths`);
            table.sourceModel.setProperty(0, "label", "a longer experiment");
            const before = table.contentWidths[1];
            tryVerify(() => table.contentWidths[1] > before && !table.measureRunning && !table.refitting);
            compare(table.reads > 0, data.statusNamed, `${table.reads} names read after a change`);
        }
        function test_a_generated_table_fits_its_drawn_cells() {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            generated.source = Session.project.currentExperiment.text;
            tryVerify(() => ItemLocator.findUnder(generated, "generated.excluded_region.list") !== null);
            const table = ItemLocator.findUnder(generated, "generated.excluded_region.list");
            tryVerify(() => table.drawn && !table.refitting && table.count > 0 && table.itemAtIndex(table.count - 1) !== null);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            const rows = [];
            for (let row = 0; row < table.count; ++row)
                rows.push(table.itemAtIndex(row));
            fuzzyCompare(table.contentWidths[1], table.fitColumns(rows)[1], 1, "the ID");
        }
        // A parameter's name is a line of icons and texts: the pieces' widths added are the drawn line's.
        function test_the_parameters_fit_their_drawn_names_data() {
            return [
                {
                    tag: "displacements",
                    project: "pd-neut-cwl_lbco-hrpt"
                },
                {
                    tag: "moments",
                    project: "pd-neut-cwl_nio-d20_synthetic"
                }
            ];
        }
        function test_the_parameters_fit_their_drawn_names(data) {
            verify(Session.openProject(Qt.resolvedUrl(`../../../tests/fixtures/projects/${data.project}/project`)), Session.lastError);
            parameters.visible = true;
            parameters.project = Session.project;
            const table = ItemLocator.findUnder(parameters, "parameters.list");
            tryVerify(() => table.drawn && !table.refitting && table.count > 0 && table.contentWidths[1] > 0, 20000);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            const namesAreWhole = when => {
                let widest = 0;
                for (let row = 0; row < table.count; ++row) {
                    table.positionViewAtIndex(row, ListView.Contain);
                    table.forceLayout();
                    widest = Math.max(widest, ItemLocator.findUnder(table, `parameters.name.${row}`).implicitWidth);
                }
                verify(table.contentWidths[1] >= widest, `${when}: ${table.contentWidths[1]} px hold the widest name's ${widest} px`);
                fuzzyCompare(table.contentWidths[1], widest, 1, when);
            };
            namesAreWhole("opened");
            // An edit and a filter make no row either, and the column still holds the whole names of the rows shown.
            const parameter = table.sourceModel.parameterAt(0), all = table.count;
            parameter.value = parameter.value + 0.001;
            table.sourceModel.nameFilter = "scale";
            wait(1300);
            tryVerify(() => table.count > 0 && table.count < all && !table.refitting);
            namesAreWhole("filtered");
            table.sourceModel.nameFilter = "";
            tryVerify(() => table.count === all && !table.refitting);
            wait(50);
            namesAreWhole("the filter taken away");
            compare(table.measureRun, 0);
        }
        // A table made narrower has its new columns in every painted frame; with the old ones its numbers were cut.
        function test_the_parameters_narrow_with_their_width() {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            const table = ItemLocator.findUnder(createTemporaryObject(parametersComponent, root), "parameters.list");
            tryVerify(() => table.drawn && !table.refitting && table.count > 0 && table.contentWidths[1] > 0, 20000);
            wait(100);
            let frames = 0;
            const late = [], layouts = [];
            const holds = when => {
                const used = JSON.stringify(Array.from(table.columns)), wanted = JSON.stringify(Array.from(table.wantedColumns));
                if (used !== wanted)
                    late.push(`${when}, ${table.width} px: ${used}, wanted ${wanted}`);
                if (!layouts.includes(used))
                    layouts.push(used);
            };
            const note = () => {
                ++frames;
                holds("painted");
            };
            root.Window.window.afterRendering.connect(note);
            for (let width = 620; width >= 380; width -= 20) {
                table.width = width;
                holds("set");
                wait(20);
            }
            root.Window.window.afterRendering.disconnect(note);
            verify(frames > 5, `${frames} frames`);
            verify(layouts.length > 5, `${layouts.length} layouts`);
            compare(late.length, 0, late.join("\n"));
        }
        // The values a fit started from: the name is the parameters' line, drawn without margins.
        function test_the_fit_start_values_fit_their_drawn_names() {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            tryVerify(() => !Session.project.calculating, 20000);
            Session.project.analysis.maxIterations = 1;
            Session.project.fit.start();
            tryVerify(() => Session.project.analysis.fitStart.rowCount() > 0 && !Session.project.fit.running, 30000);
            const table = createTemporaryObject(fitStartComponent, root);
            tryVerify(() => table.drawn && !table.refitting && !table.measureRunning && table.itemAtIndex(0) !== null, 20000);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            let widest = 0;
            for (let row = 0; row < table.count; ++row) {
                table.positionViewAtIndex(row, ListView.Contain);
                table.forceLayout();
                widest = Math.max(widest, ItemLocator.findUnder(table, `fitStart.name.${row}`).implicitWidth);
            }
            verify(widest > 0 && table.contentWidths[1] >= widest, `${table.contentWidths[1]} px hold ${widest} px`);
            fuzzyCompare(table.contentWidths[1], widest, 1, "the widest name");
        }
        // The other tables whose texts are named: a moment's ion with its list's arrow, a structure's name, and the
        // measured points, whose status is an icon.
        function test_other_named_tables_fit_their_drawn_cells_data() {
            return [
                {
                    tag: "moments",
                    list: "atomSiteMoments.list",
                    columns: [1, 2, 9]
                },
                {
                    tag: "structures",
                    list: "structures.list",
                    columns: [2]
                },
                {
                    tag: "measured points",
                    list: "data.list",
                    columns: [8]
                }
            ];
        }
        function test_other_named_tables_fit_their_drawn_cells(data) {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_nio-d20_synthetic/project")), Session.lastError);
            const holder = createTemporaryObject(othersComponent, root, {
                only: data.list
            });
            const table = ItemLocator.findUnder(holder, data.list);
            verify(table);
            tryVerify(() => table.drawn && !table.refitting && table.count > 0 && table.itemAtIndex(0) !== null, 20000);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            const declared = table.contentWidths, rows = [];
            for (let row = 0; row < Math.min(table.count, 200); ++row)
                if (table.itemAtIndex(row))
                    rows.push(table.itemAtIndex(row));
            const drawn = table.fitColumns(rows);
            for (const column of data.columns) {
                const title = table.headerItem.contentRowData[column].implicitWidth;
                verify(Math.max(declared[column], title) >= drawn[column] - 1, `column ${column}: ${declared[column]} px, title ${title} px, hold ${drawn[column]} px`);
                verify(declared[column] <= drawn[column] + 1, `column ${column}: ${declared[column]} px are the drawn ${drawn[column]} px`);
            }
        }
        function test_the_columns_fit_the_drawn_cells_data() {
            return [
                {
                    tag: "letters of a list",
                    project: "pd-neut-cwl_lbco-hrpt"
                },
                {
                    tag: "longer positions",
                    project: "pd-neut-cwl_y2o3-spodi"
                }
            ];
        }
        function test_the_columns_fit_the_drawn_cells(data) {
            verify(Session.openProject(Qt.resolvedUrl(`../../../tests/fixtures/projects/${data.project}/project`)), Session.lastError);
            group.structure = Session.project.currentStructure;
            const table = ItemLocator.findUnder(group, "atomSites.list");
            verify(table);
            tryVerify(() => table.drawn && !table.refitting && table.count === group.sites.count && table.itemAtIndex(table.count - 1) !== null);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            const rows = [];
            for (let row = 0; row < table.count; ++row)
                rows.push(table.itemAtIndex(row));
            const declared = [table.contentWidths[1], table.contentWidths[6]];
            const drawn = table.fitColumns(rows);
            // Within a pixel: an input rounds its width with its caret's room, the table without it.
            fuzzyCompare(declared[0], drawn[1], 1, "the label");
            fuzzyCompare(declared[1], drawn[6], 1, "the Wyckoff position");
            for (let row = 0; row < table.count; ++row) {
                const label = ItemLocator.findUnder(table, `atomSite.label.${row}`);
                verify(label.contentWidth <= label.width - label.leftPadding - label.rightPadding, `the label of row ${row} is whole`);
                const box = ItemLocator.findUnder(table, `atomSite.wyckoffLetter.${row}`);
                verify(box.visible && box.width >= box.fittedWidth, `the position of row ${row} is whole`);
            }
            // A longer label widens its column, again without a row.
            const before = table.fittedWidths[1];
            verify(group.sites.setText(0, "label", "A_much_longer_label"), Session.lastError);
            tryVerify(() => table.fittedWidths[1] > before);
            compare(table.measureRun, 0);
        }
    }
}
