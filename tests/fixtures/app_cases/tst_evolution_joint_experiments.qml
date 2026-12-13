// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A series of joint fits of two experiments, each in its own file (the owner, 2026-12-12). Before any point is fitted
// the one-experiment list already holds every free experiment parameter, as the common list does; once the series
// records its columns, one it records that is no longer free joins them. An experiment lists only what it has a
// curve of: a parameter another experiment lacks is not listed under it. The common list shows each experiment's
// parameters too, a group per experiment after the structure's, and picking one shows that experiment's curve. The
// scope box reads All experiments / One experiment here, and Common / Per bank for the banks of one experiment.
Item {
    id: root

    width: 900
    height: 700

    TestCase {
        id: test

        name: "EvolutionJointExperiments"
        when: windowShown

        readonly property EvolutionViewModel evolution: Session.project ? Session.project.evolution : null
        function names() {
            const model = evolution.parameters;
            const out = [];
            for (let i = 0; i < model.count; ++i)
                out.push(model.text(i, "name"));
            return out;
        }
        function groupOf(name) {
            return evolution.parameters.text(names().indexOf(name), "group");
        }
        function groups() {
            const model = evolution.parameters;
            const out = [];
            for (let i = 0; i < model.count; ++i)
                if (i === 0 || model.text(i, "group") !== model.text(i - 1, "group"))
                    out.push(model.text(i, "group"));
            return out;
        }
        function own(list) {
            return list.filter(name => !name.startsWith("fit_result."));
        }
        function open(url) {
            Session.closeProject();
            verify(Session.openProject(url), Session.lastError);
            tryVerify(() => evolution !== null && evolution.series, 5000);
        }
        function cleanupTestCase() {
            Session.closeProject();
        }
        // The points' results.csv rows, as the series writes them: a point is done once its row exists, and a refused
        // point's row has nan where its fit produced nothing.
        function writeResults(copy, rows) {
            const lines = ["point,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations"].concat(rows);
            verify(TestFiles.writeText(copy + "/analysis/results.csv", lines.join("\n") + "\n"));
        }

        function test_a_before_any_point() {
            open(Qt.resolvedUrl("evolution_joint"));
            verify(!evolution.fitted, "no point is fitted yet");
            verify(!evolution.banks, "two experiments, each in its own file");
            compare(evolution.experiments, ["wish_1_10", "wish_2_9"]);

            evolution.perExperiment = true;
            tryVerify(() => own(names()).length > 0, 5000, "the free experiment parameters are listed before any fit");
            const planned = names();
            // wish_1_10 has background points wish_2_9 lacks: only wish_1_10 has a curve of them.
            const lists = [];
            for (let e = 0; e < 2; ++e) {
                evolution.currentExperiment = e;
                lists.push(names());
            }
            const onlyFirst = own(lists[0]).filter(name => lists[1].indexOf(name) < 0);
            verify(onlyFirst.length > 0, "wish_1_10's own background points");
            for (const name of onlyFirst)
                verify(planned.indexOf(name) >= 0, `${name} with every experiment shown`);
            evolution.currentExperiment = -1;

            evolution.perExperiment = false;
            const common = names();
            for (const name of onlyFirst) {
                verify(common.indexOf("wish_1_10." + name) >= 0, `wish_1_10.${name} under Common`);
                verify(common.indexOf("wish_2_9." + name) < 0, `wish_2_9 has no ${name}`);
            }
            const order = groups();
            verify(order.indexOf("ncaf") >= 0, order.join(", "));
            for (const experiment of evolution.experiments) {
                verify(order.indexOf(experiment) > order.indexOf("ncaf"), `${experiment} after the structure: ${order}`);
                const entries = common.filter(name => groupOf(name) === experiment);
                verify(entries.length > 0, `${experiment}'s parameters under Common`);
                for (const name of entries)
                    verify(name.startsWith(experiment + "."), name);
            }
            for (const name of own(planned))
                verify(common.indexOf("wish_2_9." + name) >= 0 || common.indexOf("wish_1_10." + name) >= 0, name);

            // Picking an experiment's parameter shows that experiment's curve of it.
            const picked = common.find(name => groupOf(name) === "wish_2_9");
            evolution.currentParameter = common.indexOf(picked);
            verify(evolution.perExperiment);
            compare(evolution.currentExperiment, 1);
            compare(evolution.yTitle, picked.slice("wish_2_9.".length));
        }

        // The banks of one experiment (the five-bank example, in a scratch copy): the same list before any point, then
        // once the series records its points, with a column recorded while that parameter was free. Only the bank whose
        // rows hold a value in it lists it.
        function test_b_once_the_series_records_its_columns() {
            const copy = TestFiles.copyFolder(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project"));
            verify(copy !== "", "a scratch copy of the five-bank example");
            open(TestFiles.url(copy));
            verify(evolution.banks, "five banks of one experiment file");
            verify(!evolution.fitted, "no point is fitted yet");
            evolution.perExperiment = true;
            tryVerify(() => own(names()).length > 0, 5000, "the free bank parameters are listed before any fit");
            const planned = names();
            const banks = Array.from(evolution.experiments);
            const ownLists = [];
            for (let e = 0; e < banks.length; ++e) {
                evolution.currentExperiment = e;
                ownLists.push(own(names()));
            }
            evolution.currentExperiment = -1;

            const extra = "absorption.no_longer_free";
            const recorded = own(planned).concat([extra]);
            const columns = ["point", "experiment", "file_path", "file_size", "file_modified", "fit_result.chi_square", "fit_result.n_data_points"];
            for (const name of recorded)
                columns.push(name, name + ".uncertainty");
            const lines = [columns.join(",")];
            for (let e = 0; e < banks.length; ++e) {
                const row = ["1", banks[e], "data/x_" + banks[e] + ".xye", "1", "1", "1", "10"];
                for (const name of recorded) {
                    const held = name === extra ? e === 0 : ownLists[e].indexOf(name) >= 0;
                    row.push(held ? "1.5" : "", held ? "0.1" : "");
                }
                lines.push(row.join(","));
            }
            verify(TestFiles.writeText(copy + "/analysis/results_experiments.csv", lines.join("\n") + "\n"));
            writeResults(copy, ["1,1.2,true,3"]);
            open(TestFiles.url(copy));

            evolution.perExperiment = true;
            tryVerify(() => names().indexOf(extra) >= 0, 5000, names().join(", "));
            const listed = names();
            for (const name of planned)
                verify(listed.indexOf(name) >= 0, name);
            verify(listed.indexOf(extra) > listed.indexOf(own(planned)[0]), "after the free ones");
            evolution.currentExperiment = 1;
            verify(names().indexOf(extra) < 0, `${banks[1]} holds no ${extra}`);
            evolution.currentExperiment = 0;
            verify(names().indexOf(extra) >= 0, `${banks[0]} holds ${extra}`);
            evolution.currentExperiment = -1;

            evolution.perExperiment = false;
            const common = names();
            verify(common.indexOf(banks[0] + "." + extra) >= 0, common.join(", "));
            compare(groupOf(banks[0] + "." + extra), banks[0]);
            verify(common.indexOf(banks[1] + "." + extra) < 0, `no ${banks[1]}.${extra}`);
        }

        // Recorded rows kept after the phase's link is disabled in one experiment: that experiment has no curve of the
        // phase's scale, though the other still enables the phase. A column holding only a missing value lists nowhere.
        function test_c_retained_rows_after_a_phase_toggle() {
            const copy = TestFiles.copyFolder(Qt.resolvedUrl("evolution_joint"));
            verify(copy !== "", "a scratch copy of the fixture");
            open(TestFiles.url(copy));
            evolution.perExperiment = true;
            tryVerify(() => own(names()).length > 0, 5000);
            const scale = names().find(name => name.startsWith("linked_structure.") && name.endsWith(".scale"));
            verify(scale !== undefined, names().join(", "));
            const missing = "absorption.missing_only";
            const columns = ["point", "experiment", "file_path", "file_size", "file_modified", "fit_result.chi_square", "fit_result.n_data_points", scale, scale + ".uncertainty", missing, missing + ".uncertainty"];
            const lines = [columns.join(",")];
            lines.push(["1", "wish_1_10", "a_wish_1_10.xye", "1", "1", "1", "10", "37.0", "0.1", "", ""].join(","));
            lines.push(["1", "wish_2_9", "a_wish_2_9.xye", "1", "1", "1", "10", "36.1", "0.1", "nan", "nan"].join(","));
            verify(TestFiles.writeText(copy + "/analysis/results_experiments.csv", lines.join("\n") + "\n"));
            writeResults(copy, ["1,1.2,true,3"]);
            // The link of wish_2_9 disabled, as the Experiment page's switch saves it.
            const path = copy + "/experiments/wish_2_9.edi";
            const text = TestFiles.readText(path);
            const edited = text.replace("_linked_structure.scale\nncaf 36.15453()", "_linked_structure.scale\n_linked_structure.enabled\nncaf 36.15453 false");
            verify(edited !== text, "the fixture's link loop");
            verify(TestFiles.writeText(path, edited));
            open(TestFiles.url(copy));

            evolution.perExperiment = true;
            evolution.currentExperiment = 1;
            verify(names().indexOf(scale) < 0, `wish_2_9 has no curve of ${scale}`);
            verify(names().indexOf(missing) < 0, `no curve of ${missing}`);
            evolution.currentExperiment = 0;
            verify(names().indexOf(scale) >= 0, `wish_1_10 keeps ${scale}`);
            verify(names().indexOf(missing) < 0, `no curve of ${missing}`);
            evolution.currentExperiment = -1;
            evolution.perExperiment = false;
            const common = names();
            verify(common.indexOf("wish_2_9." + scale) < 0, common.join(", "));
            verify(common.indexOf("wish_1_10." + scale) >= 0, common.join(", "));
            verify(common.indexOf("wish_2_9." + missing) < 0 && common.indexOf("wish_1_10." + missing) < 0, missing);
        }

        // A point refused after its fit stepped: its bank rows hold the finite values its fit started from, its
        // results.csv row nan. A column only that point holds has no curve and lists nowhere; one the successful point
        // holds lists, for each experiment holding it.
        function test_d_a_refused_point_with_finite_bank_values() {
            const copy = TestFiles.copyFolder(Qt.resolvedUrl("evolution_joint"));
            verify(copy !== "", "a scratch copy of the fixture");
            const fitted = "absorption.fitted_once";
            const refused = "absorption.refused_only";
            const columns = ["point", "experiment", "file_path", "file_size", "file_modified", "fit_result.chi_square", "fit_result.n_data_points", fitted, fitted + ".uncertainty", refused, refused + ".uncertainty"];
            const lines = [columns.join(",")];
            lines.push(["1", "wish_1_10", "a_wish_1_10.xye", "1", "1", "1.1", "10", "0.5", "0.1", "", ""].join(","));
            lines.push(["1", "wish_2_9", "a_wish_2_9.xye", "1", "1", "1.3", "10", "", "", "", ""].join(","));
            lines.push(["2", "wish_1_10", "b_wish_1_10.xye", "1", "1", "nan", "0", "0.6", "nan", "0.7", "nan"].join(","));
            lines.push(["2", "wish_2_9", "b_wish_2_9.xye", "1", "1", "nan", "0", "0.6", "nan", "0.7", "nan"].join(","));
            verify(TestFiles.writeText(copy + "/analysis/results_experiments.csv", lines.join("\n") + "\n"));
            writeResults(copy, ["1,1.2,true,3", "2,nan,false,2"]);
            open(TestFiles.url(copy));

            evolution.perExperiment = true;
            evolution.currentExperiment = 0;
            tryVerify(() => names().indexOf(fitted) >= 0, 5000, names().join(", "));
            verify(names().indexOf(refused) < 0, `wish_1_10 has no curve of ${refused}`);
            evolution.currentExperiment = 1;
            verify(names().indexOf(fitted) < 0, `wish_2_9 has only a refused value of ${fitted}`);
            verify(names().indexOf(refused) < 0, `wish_2_9 has no curve of ${refused}`);
            evolution.currentExperiment = -1;
            verify(names().indexOf(refused) < 0, names().join(", "));
            evolution.perExperiment = false;
            const common = names();
            verify(common.indexOf("wish_1_10." + fitted) >= 0, common.join(", "));
            verify(common.indexOf("wish_2_9." + fitted) < 0, common.join(", "));
            verify(common.indexOf("wish_1_10." + refused) < 0 && common.indexOf("wish_2_9." + refused) < 0, common.join(", "));
        }
    }
}
