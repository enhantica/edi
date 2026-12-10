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
            width: 1
            height: 25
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
            return Array.from({length: count}, (_, row) => {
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
                {tag: "aliases", component: "AliasesGroup", table: "aliases.list"},
                {tag: "anisotropic-displacements", component: "AtomSiteAdpGroup", table: "atomSiteAdps.list"},
                {tag: "atom-sites", component: "AtomSitesGroup", table: "atomSites.list"},
                {tag: "background-points", component: "BackgroundGroup", table: "background.list"},
                {tag: "background-terms", component: "BackgroundGroup", table: "background.terms"},
                {tag: "bonds", component: "BondsGroup", table: "geom.bonds"},
                {tag: "constraints", component: "ConstraintsGroup", table: "constraints.list"},
                {tag: "excluded-regions", component: "ExcludedRegionsGroup", table: "excludedRegions.list"},
                {tag: "fit-start", component: "FitStartGroup", table: "fitStart.list"},
                {tag: "joint-fit", component: "JointFitGroup", table: "jointFit.list"},
                {tag: "k-search", component: "KSearchGroup", table: "kSearch.list"},
                {tag: "linked-structures", component: "LinkedStructureGroup", table: "linkedStructure.list"},
                {tag: "magnetic-form-factors", component: "MagneticFormFactorsGroup", table: "magneticFormFactors.list"},
                {tag: "measured-points", component: "MeasuredRangeGroup", table: "data.list"},
                {tag: "microstructure", component: "MicrostructureTable", table: "width.list", props: {prefix: "width"}},
                {tag: "mode-amplitudes", component: "ModeTable", table: "width.modes",
                 props: {tableName: "width.modes", cellPrefix: "width.mode", uid: "iso_magneticmode.value"}},
                {tag: "moments", component: "AtomSiteMomentGroup", table: "atomSiteMoments.list"},
                {tag: "moments-converted", component: "AtomSiteMomentGroup", table: "atomSiteMoments.converted"},
                {tag: "parameters", component: "ParametersGroup", table: "parameters.list"},
                {tag: "preferred-orientation", component: "PreferredOrientationGroup", table: "preferredOrientation.list"},
                {tag: "propagation-vectors", component: "PropagationVectorsGroup", table: "propagationVectors.list"},
                {tag: "reflections", component: "ReflectionsGroup", table: "reflections.list"},
                {tag: "scattering-lengths", component: "ScatteringLengthsGroup", table: "scatteringLengths.list"},
                {tag: "single-crystal-reflections", component: "SingleCrystalTable", table: "singleCrystal.reflections"},
                {tag: "sequential-extract", component: "SequentialExtractGroup", table: "sequentialExtract.list"},
                {tag: "examples", component: "ExamplesGroup", table: "examples.list"}
            ];
        }

        function test_production_table_width_work_is_bounded(data) {
            const component = Qt.createComponent("edi.app", data.component);
            compare(component.status, Component.Ready, component.errorString());
            const props = Object.assign({width: 800, visible: true}, data.props ?? {});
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
            tryVerify(() => !table.refitting && !table.measureRunning, 5000,
                      "The production table finishes its initial layout");
            // Supply a large model without constructing scientific calculations or interpreting its view delegates.
            // Keep the production column declarations and measure the shared sizing route they actually select.
            const roles = table.columnKinds.map((kind, column) => {
                const declared = table.columnTexts[column];
                return typeof declared === "string" ? declared : (declared?.role ?? "");
            }).filter(role => role !== "");
            const host = table.measuringHost;
            // Parameters uses the delegate route. Empty-model width publications do not size rows.
            const countDelegateRuns = data.tag === "parameters";
            const delegateRuns = new Set();
            let measuredRows = 0;
            let previous = host.children.length;
            host.childrenChanged.connect(() => {
                const now = host.children.length;
                if (now > previous) {
                    measuredRows += now - previous;
                    delegateRuns.add(table.measureRun);
                }
                previous = now;
            });
            let publications = 0;
            table.contentWidthsChanged.connect(() => ++publications);
            const widthPasses = () => countDelegateRuns ? delegateRuns.size : publications;
            const samples = [];
            for (const count of [1201, 4097]) {
                const reads = {};
                roles.forEach(role => reads[role] = []);
                publications = 0;
                delegateRuns.clear();
                measuredRows = 0;
                table.sourceModel = source(count, roles, reads, "sample " + count);
                tryCompare(table, "count", count, 5000, "The view receives the complete synthetic model");
                tryVerify(() => widthPasses() > 0 && !table.refitting && !table.measureRunning,
                          5000, "The real table completes its width work");
                if (countDelegateRuns)
                    compare(widthPasses(), 1, data.table + " makes measuring delegates in one run per model change");
                else
                    compare(widthPasses(), 1, data.table + " publishes one width pass per complete model change");
                verify(measuredRows <= 200, data.table + " uses at most 200 measuring delegates");
                for (const role of roles)
                    verify(reads[role].length <= 200, data.table + " limits reads of " + role + " to 200 rows");
                samples.push([measuredRows, ...roles.map(role => reads[role].length)]);
            }
            compare(samples[1], samples[0], data.table + " does the same width work at both long row counts");
        }

        function test_whole_table_changes_fit_one_bounded_sample_data() {
            return [
                {tag: "name", kinds: ["index", "name", "control"], texts: ["", "name", ""], roles: ["name"]},
                {tag: "id-file", kinds: ["name", "text", "mark"], texts: ["id", "file", ""], roles: ["id", "file"]},
                {tag: "editable-identifier", kinds: ["name", "value", "unit"],
                 texts: [{role: "id", edited: true}], roles: ["id"]},
                {tag: "numeric-and-controls", kinds: ["index", "number", "value", "uncertainty", "change",
                    "displacement", "unit", "mark", "control"], texts: [], roles: []}
            ];
        }

        function test_whole_table_changes_fit_one_bounded_sample(data) {
            const table = createTemporaryObject(tableComponent, surface, {columnKinds: data.kinds});
            verify(table !== null, "The shared DataTable instantiates");
            verify(table.columnTexts !== undefined, "The shared table accepts declared text roles");
            tryVerify(() => !table.refitting, 3000, "The empty table's initial layout finishes");
            const reserved = ["index", "number", "value", "uncertainty", "change", "displacement", "unit", "mark", "control"];
            table.columnTexts = data.kinds.map((kind, index) => reserved.includes(kind) ? kind : data.texts[index]);
            const accessed = data.roles.concat(reserved);
            let passes = 0;
            table.contentWidthsChanged.connect(() => ++passes);
            let reference = [];
            for (const [prefix, count] of [["load", 1201], ["replace", 4097], ["undo", 1201], ["reopen", 4097]]) {
                const observed = {};
                accessed.forEach(role => observed[role] = []);
                passes = 0;
                table.sourceModel = source(count, accessed, observed, prefix);
                tryCompare(table, "count", count, 5000, "The view receives the complete synthetic model");
                tryVerify(() => passes > 0 && !table.refitting && !table.measureRunning,
                          5000, "The entire model change finishes measuring: " + prefix);
                verify(waitForPolish(table), "The changed width pass completes its layout");
                compare(passes, 1, "A complete model change publishes one width pass: " + prefix);
                for (const role of reserved)
                    compare(observed[role].length, 0, "Fixed columns never read rows to size " + role);
                const sizes = data.roles.map(role => {
                    const reads = observed[role];
                    verify(reads.length > 0 && reads.length <= 200,
                           role + " uses at most 200 row texts: " + prefix + " read " + reads.length);
                    compare(new Set(reads).size, reads.length, "Each sampled " + role + " is read once per change");
                    return reads.length;
                });
                if (prefix === "load")
                    reference = sizes;
                else
                    compare(sizes, reference, "Text measuring work is independent of the long model size: " + prefix);
            }
        }
    }
}
