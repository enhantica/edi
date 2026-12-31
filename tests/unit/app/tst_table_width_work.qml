// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app

Item {
    id: surface
    width: 900
    height: 600

    Component {
        id: tableComponent
        DataTable {
            width: 800
            height: 200
            // The inert view delegate never reads these roles. Only width fitting can touch the accessors.
            delegate: Item {
                width: 1
                height: 25
            }
        }
    }

    Component {
        id: inertRow
        Item {
            required property int index
            width: 1
            height: 25
        }
    }

    // Cells of declared sizes, so every expected width and padding below is worked out by hand and no font takes part.
    component SizedText: Item {
        property real contentWidth: 0
        property real leftPadding: 0
        property real rightPadding: 0
        property int horizontalAlignment: 0
    }
    component SizedNumber: Item {
        property real measuredNumberWidth: 0
        property real leftPadding: 0
        property real rightPadding: 0
        property int columnAlignment: 0
    }
    component SizedBox: Item {
        property bool checked: false
        property Item indicator: Item {
            width: 16.25
        }
        property real leftPadding: 0
        property real rightPadding: 0
        property int horizontalAlignment: 0
    }
    component SizedIcon: Item {
        property bool ring: false
        property int horizontalAlignment: 0
        implicitWidth: 20
    }

    Component {
        id: declaredRow
        Item {
            id: sizedRow
            property alias contentRowData: cells.data
            property alias cellRow: cells
            property real textWidth: 100.25
            property real numberWidth: 50.25
            width: 400
            height: 25
            Row {
                id: cells
                Item {
                    implicitWidth: 30
                }
                SizedText {
                    contentWidth: sizedRow.textWidth
                }
                SizedNumber {
                    measuredNumberWidth: sizedRow.numberWidth
                }
                SizedBox {}
                SizedIcon {}
            }
        }
    }

    Component {
        id: declaredTable
        DataTable {
            width: 800
            // The number is the last flexible column, which holds the table's spare width.
            columns: [30, -1, -1, 40, 20]
            header: declaredRow
            delegate: declaredRow
        }
    }

    TestCase {
        id: test
        name: "TableWidthWork"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        function source(count, declared, reads, prefix) {
            return Array.from({
                length: count
            }, (_, row) => {
                const record = {};
                declared.forEach(role => Object.defineProperty(record, role, {
                        get: () => {
                            reads[role].push(row);
                            return prefix + role + " " + row;
                        }
                    }));
                return record;
            });
        }

        function test_production_table_width_work_is_bounded_data() {
            return [
                {
                    tag: "aliases",
                    component: "AliasesGroup",
                    table: "aliases.list"
                },
                {
                    tag: "anisotropic-displacements",
                    component: "AtomSiteAdpGroup",
                    table: "atomSiteAdps.list"
                },
                {
                    tag: "atom-sites",
                    component: "AtomSitesGroup",
                    table: "atomSites.list"
                },
                {
                    tag: "background-points",
                    component: "BackgroundGroup",
                    table: "background.list"
                },
                {
                    tag: "background-terms",
                    component: "BackgroundGroup",
                    table: "background.terms"
                },
                {
                    tag: "bonds",
                    component: "BondsGroup",
                    table: "geom.bonds"
                },
                {
                    tag: "constraints",
                    component: "ConstraintsGroup",
                    table: "constraints.list"
                },
                {
                    tag: "excluded-regions",
                    component: "ExcludedRegionsGroup",
                    table: "excludedRegions.list"
                },
                {
                    tag: "fit-start",
                    component: "FitStartGroup",
                    table: "fitStart.list"
                },
                {
                    tag: "joint-fit",
                    component: "JointFitGroup",
                    table: "jointFit.list"
                },
                {
                    tag: "k-search",
                    component: "KSearchGroup",
                    table: "kSearch.list"
                },
                {
                    tag: "linked-structures",
                    component: "LinkedStructureGroup",
                    table: "linkedStructure.list"
                },
                {
                    tag: "magnetic-form-factors",
                    component: "MagneticFormFactorsGroup",
                    table: "magneticFormFactors.list"
                },
                {
                    tag: "measured-points",
                    component: "MeasuredRangeGroup",
                    table: "data.list"
                },
                {
                    tag: "microstructure",
                    component: "MicrostructureTable",
                    table: "width.list",
                    props: {
                        prefix: "width"
                    }
                },
                {
                    tag: "mode-amplitudes",
                    component: "ModeTable",
                    table: "width.modes",
                    props: {
                        tableName: "width.modes",
                        cellPrefix: "width.mode",
                        uid: "iso_magneticmode.value"
                    }
                },
                {
                    tag: "moments",
                    component: "AtomSiteMomentGroup",
                    table: "atomSiteMoments.list"
                },
                {
                    tag: "moments-converted",
                    component: "AtomSiteMomentGroup",
                    table: "atomSiteMoments.converted"
                },
                {
                    tag: "parameters",
                    component: "ParametersGroup",
                    table: "parameters.list"
                },
                {
                    tag: "preferred-orientation",
                    component: "PreferredOrientationGroup",
                    table: "preferredOrientation.list"
                },
                {
                    tag: "propagation-vectors",
                    component: "PropagationVectorsGroup",
                    table: "propagationVectors.list"
                },
                {
                    tag: "reflections",
                    component: "ReflectionsGroup",
                    table: "reflections.list"
                },
                {
                    tag: "scattering-lengths",
                    component: "ScatteringLengthsGroup",
                    table: "scatteringLengths.list"
                },
                {
                    tag: "single-crystal-reflections",
                    component: "SingleCrystalTable",
                    table: "singleCrystal.reflections"
                },
                {
                    tag: "sequential-extract",
                    component: "SequentialExtractGroup",
                    table: "sequentialExtract.list"
                },
                {
                    tag: "examples",
                    component: "ExamplesGroup",
                    table: "examples.list"
                }
            ];
        }

        function test_production_table_width_work_is_bounded(data) {
            const component = Qt.createComponent("edi.app", data.component);
            compare(component.status, Component.Ready, component.errorString());
            const props = Object.assign({
                width: 800,
                visible: true
            }, data.props ?? {});
            if (["BackgroundGroup", "MeasuredRangeGroup"].includes(data.component)) {
                verify(Session.createProject("width-probe", "Generated width gate"));
                verify(Session.project.createExperiment());
                props.experiment = Session.project.currentExperiment;
                if (data.tag === "background-terms")
                    props.experiment.backgroundType = "chebyshev";
            }
            const root = createTemporaryObject(component, surface, props);
            verify(root !== null, "The production group instantiates: " + data.component);
            if (root.collapsed !== undefined)
                root.collapsed = false;
            const table = root.objectName === data.table ? root : findChild(root, data.table);
            verify(table !== null, "The production DataTable is present: " + data.table);
            table.visible = true;
            table.height = 140;
            table.delegate = inertRow;
            tryVerify(() => !table.refitting && !table.measureRunning, 5000, "The production table finishes its initial layout");
            // Supply a large model without constructing scientific calculations or interpreting its view delegates.
            // Keep the production column declarations and measure the shared sizing route they actually select.
            const roles = table.columnKinds.map((kind, column) => {
                const declared = table.columnTexts[column];
                return typeof declared === "string" ? declared : (declared?.role ?? "");
            }).filter(role => role !== "");
            const host = table.measuringHost;
            let measuredRows = [];
            let previous = host.children.length;
            host.childrenChanged.connect(() => {
                const children = host.children;
                for (let i = previous; i < children.length; ++i)
                    measuredRows.push(children[i].index);
                previous = children.length;
            });
            let passes = 0;
            table.contentWidthsChanged.connect(() => ++passes);
            const samples = [];
            for (const count of [1201, 4097]) {
                const reads = {};
                roles.forEach(role => reads[role] = []);
                passes = 0;
                measuredRows = [];
                table.sourceModel = source(count, roles, reads, "sample " + count);
                tryCompare(table, "count", count, 5000, "The view receives the complete synthetic model");
                tryVerify(() => passes > 0 && !table.refitting && !table.measureRunning, 5000, "The real table completes its width work");
                compare(passes, 1, data.table + " publishes one width pass per complete model change");
                const expected = sampledRows(count);
                const distinct = Array.from(new Set(measuredRows)).sort((a, b) => a - b);
                if (measuredRows.length) {
                    compare(distinct, expected, data.table + " measures the first 200 delegates and the last row");
                    const lastCreations = measuredRows.filter(row => row === count - 1).length;
                    verify(lastCreations === 1 || lastCreations === 2, data.table + " creates the last delegate once, or twice across slices");
                    compare(measuredRows.length, 200 + lastCreations, data.table + " creates 201 delegates, or 202 if the last row is measured twice");
                }
                for (const role of roles) {
                    if (reads[role].length)
                        compare(reads[role], expected, data.table + " reads the first 200 and last row of " + role);
                }
                samples.push([distinct.length, ...roles.map(role => reads[role].length)]);
            }
            compare(samples[1], samples[0], data.table + " does the same width work at both long row counts");
        }

        function test_whole_table_changes_fit_one_bounded_sample_data() {
            return [
                {
                    tag: "name",
                    kinds: ["index", "name", "control"],
                    texts: ["", "name", ""],
                    roles: ["name"]
                },
                {
                    tag: "id-file",
                    kinds: ["name", "text", "mark"],
                    texts: ["id", "file", ""],
                    roles: ["id", "file"]
                },
                {
                    tag: "editable-identifier",
                    kinds: ["name", "value", "unit"],
                    texts: [
                        {
                            role: "id",
                            edited: true
                        }
                    ],
                    roles: ["id"]
                },
                {
                    tag: "numeric-and-controls",
                    kinds: ["index", "number", "value", "uncertainty", "change", "displacement", "unit", "mark", "control"],
                    texts: [],
                    roles: []
                }
            ];
        }

        function test_whole_table_changes_fit_one_bounded_sample(data) {
            const table = createTemporaryObject(tableComponent, surface, {
                columnKinds: data.kinds
            });
            verify(table !== null, "The shared DataTable instantiates");
            verify(table.columnTexts !== undefined, "The shared table accepts declared text roles");
            tryVerify(() => !table.refitting, 3000, "The empty table's initial layout finishes");
            const reserved = ["index", "number", "value", "uncertainty", "change", "displacement", "unit", "mark", "control"];
            table.columnTexts = data.kinds.map((kind, index) => reserved.includes(kind) ? kind : data.texts[index]);
            const accessed = data.roles.concat(reserved);
            let passes = 0;
            table.contentWidthsChanged.connect(() => ++passes);
            for (const [prefix, count] of [["load", 1201], ["replace", 4097], ["undo", 1201], ["reopen", 4097]]) {
                const observed = {};
                accessed.forEach(role => observed[role] = []);
                passes = 0;
                table.sourceModel = source(count, accessed, observed, prefix);
                tryCompare(table, "count", count, 5000, "The view receives the complete synthetic model");
                tryVerify(() => passes > 0 && !table.refitting && !table.measureRunning, 5000, "The entire model change finishes measuring: " + prefix);
                verify(waitForPolish(table), "The changed width pass completes its layout");
                compare(passes, 1, "A complete model change publishes one width pass: " + prefix);
                for (const role of reserved)
                    compare(observed[role].length, 0, "Fixed columns never read rows to size " + role);
                const expected = sampledRows(count);
                for (const role of data.roles)
                    compare(observed[role], expected, role + " reads exactly the first 200 and last row: " + prefix);
            }
        }

        function cellsOf(row) {
            return Array.from(row.cellRow.children);
        }

        // A long table samples the first 200 rows and its final row, where a growing label can be widest.
        function sampledRows(count) {
            return [...Array.from({
                    length: 200
                }, (_, row) => row), count - 1];
        }

        function test_measured_rows_give_the_widest_cell_of_each_column() {
            const table = createTemporaryObject(declaredTable, surface);
            verify(table !== null, "The shared DataTable instantiates");
            tryVerify(() => table.headerItem !== null, 3000, "The table makes its header");
            compare(table.fillerIndex, 2, "The number column holds the spare width");
            const wide = createTemporaryObject(declaredRow, surface);
            const narrow = createTemporaryObject(declaredRow, surface, {
                textWidth: 40.25,
                numberWidth: 70.25
            });
            const margin = AppSizes.tableCellMargin;
            verify(margin > 1, "A cell margin is wider than the pixel a number's left side gives up");
            // A text has the cell margin on both sides; a number one pixel less on its left; a box only the right one.
            const text = Math.ceil(100.25 + 2 * margin);
            const number = Math.ceil(70.25 + 2 * margin - 1);
            const box = Math.ceil(16.25 + margin);
            table.fillerWidth = 7;
            compare(table.fitColumns([wide, narrow], null), [30, text, number, box, 20], "Each column is as wide as its widest cell, the spare width left out");
            const [, textCell, numberCell, boxCell, glyphCell] = cellsOf(wide);
            compare(textCell.horizontalAlignment, Text.AlignLeft, "A measured text aligns left");
            compare(numberCell.columnAlignment, Text.AlignRight, "A measured number aligns right");
            compare(boxCell.horizontalAlignment, Text.AlignRight, "A measured check box aligns right");
            compare(glyphCell.horizontalAlignment, Text.AlignHCenter, "A measured icon is centred");
            const [, textTitle, numberTitle] = cellsOf(table.headerItem);
            compare(textTitle.horizontalAlignment, Text.AlignLeft, "A title aligns as its column's text");
            compare(numberTitle.columnAlignment, Text.AlignRight, "A title aligns as its column's number");
            compare(numberTitle.rightPadding, margin + 7, "The spare width follows the number's title");
            // The widths measured before are the least the next rows give.
            const next = createTemporaryObject(declaredRow, surface);
            compare(table.fitColumns([next], [0, 300, 0, 0, 0]), [30, 300, Math.ceil(50.25 + 2 * margin - 1), box, 20], "Earlier widths are kept");
        }

        function test_shown_rows_are_styled_again_only_after_a_change() {
            const table = createTemporaryObject(declaredTable, surface, {
                sourceModel: [
                    {},
                    {}
                ]
            });
            verify(table !== null, "The shared DataTable instantiates");
            tryVerify(() => table.itemAtIndex(1) !== null, 3000, "The table makes both rows");
            const margin = AppSizes.tableCellMargin;
            verify(margin > 1, "A cell margin is wider than the pixel a number's left side gives up");
            const rows = [table.itemAtIndex(0), table.itemAtIndex(1)];
            const numbers = rows.map(row => cellsOf(row)[2]);
            table.fillerWidth = 11;
            compare(table.fitColumns(), [0, 0, 0, 0, 0], "Shown rows are styled, not measured");
            compare(table.fitColumns(null, [1, 2, 3, 4, 5]), [1, 2, 3, 4, 5], "Shown rows keep the widths given");
            for (const row of rows) {
                const [, textCell, numberCell, boxCell, glyphCell] = cellsOf(row);
                compare(textCell.horizontalAlignment, Text.AlignLeft, "A shown text aligns left");
                compare([textCell.leftPadding, textCell.rightPadding], [margin, margin], "A text has both margins");
                compare(numberCell.columnAlignment, Text.AlignRight, "A shown number aligns right");
                compare([numberCell.leftPadding, numberCell.rightPadding], [margin - 1, margin + 11], "The spare width follows the number");
                compare(boxCell.horizontalAlignment, Text.AlignRight, "A shown check box aligns right");
                compare(glyphCell.horizontalAlignment, Text.AlignHCenter, "A shown icon is centred");
            }
            // Pin of today's behaviour: a row whose styling inputs are unchanged is passed over, so a padding set from
            // outside stays.
            numbers.forEach(cell => cell.rightPadding = 99);
            table.fitColumns();
            compare(numbers.map(cell => cell.rightPadding), [99, 99], "Unchanged rows are not styled again");
            table.fillerWidth = 4;
            table.fitColumns();
            compare(numbers.map(cell => cell.rightPadding), [margin + 4, margin + 4], "A new spare width styles every shown row again");
        }
    }
}
