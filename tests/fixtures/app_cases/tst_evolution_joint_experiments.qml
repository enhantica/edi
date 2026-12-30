// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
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

        // The banks of one experiment (the five-bank example, in a scratch copy): before any point is fitted, each
        // bank lists the free parameters its own rows will write.
        function test_b_the_banks_of_one_experiment_before_any_point() {
            const copy = TestFiles.copyFolder(ExampleRoots.fixedUrl("pd-neut-tof_ncaf-wish-5bank_scan-6p/project"));
            verify(copy !== "", "a scratch copy of the five-bank example");
            open(TestFiles.url(copy));
            verify(evolution.banks, "five banks of one experiment file");
            verify(!evolution.fitted, "no point is fitted yet");
            evolution.perExperiment = true;
            tryVerify(() => own(names()).length > 0, 5000, "the free bank parameters are listed before any fit");
            const planned = own(names());
            const banks = Array.from(evolution.experiments);
            compare(banks.length, 5);
            for (let e = 0; e < banks.length; ++e) {
                evolution.currentExperiment = e;
                const listed = own(names());
                verify(listed.length > 0, banks[e]);
                for (const name of listed)
                    verify(planned.indexOf(name) >= 0, `${banks[e]}: ${name}`);
            }
            evolution.currentExperiment = -1;
        }

        // A real series of one point, then the results files as an interrupted or refused run leaves them. A column the
        // series recorded and the template no longer frees lists where a completed point holds a value in it, as the
        // curve reader takes the points; never for a refused point (its bank rows hold the values its fit started from), an
        // interrupted write (the point row has no line break), a missing value, or a phase link the bank disables.
        function experimentNames(e) {
            evolution.perExperiment = true;
            evolution.currentExperiment = e;
            const listed = own(names());
            evolution.currentExperiment = -1;
            return listed;
        }
        function test_c_recorded_columns_follow_accepted_points() {
            const copy = TestFiles.copyFolder(Qt.resolvedUrl("evolution_joint"));
            verify(copy !== "", "a scratch copy of the fixture");
            const data = decodeURIComponent(String(ExampleRoots.fixedUrl("pd-neut-tof_ncaf-wish-5bank_scan-6p/project/data")).replace(/^file:\/\//, ""));
            const analysis = copy + "/analysis/analysis.edi";
            const plan = TestFiles.readText(analysis);
            const onePoint = plan.replace(/^_sequential_fit\.data_dir .*$/m, `_sequential_fit.data_dir "${data}"`).replace('"*_wish_1_10.xye"', '"*0_wish_1_10.xye"').replace('"*_wish_2_9.xye"', '"*0_wish_2_9.xye"');
            verify(onePoint.indexOf("*0_wish_2_9") > 0 && onePoint.indexOf(data) > 0, "the series reads one point from the example");
            verify(TestFiles.writeText(analysis, onePoint));
            open(TestFiles.url(copy));
            const fit = Session.project.fit;
            tryVerify(() => fit.available, 30000, fit.unavailableReason);
            fit.start();
            tryVerify(() => !fit.running && evolution.fitted, 300000, "the series fits its point");

            // Both experiments' rows hold the absorption value, wish_2_9's free, wish_1_10's fixed.
            verify(experimentNames(1).indexOf("absorption.abscor1") >= 0, experimentNames(1).join(", "));
            verify(experimentNames(0).indexOf("absorption.abscor1") >= 0, experimentNames(0).join(", "));

            // The template fixes one recorded experiment parameter: it stays listed by its recorded values.
            const recorded = "absorption.abscor1";
            const file = copy + "/experiments/wish_2_9.edi";
            const template = TestFiles.readText(file);
            const control = "instrument_profile.rise_alpha_0";
            const fixed = template.replace("_absorption.abscor1 -0.00400()", "_absorption.abscor1 -0.00400").replace("_instrument_profile.rise_alpha_0 0.040554()", "_instrument_profile.rise_alpha_0 0.040554");
            verify(fixed.indexOf("abscor1 -0.00400()") < 0 && fixed.indexOf("rise_alpha_0 0.040554()") < 0, "the fixture's free absorption and rise");
            verify(TestFiles.writeText(file, fixed));
            open(TestFiles.url(copy));
            verify(experimentNames(1).indexOf(recorded) >= 0, experimentNames(1).join(", "));
            verify(experimentNames(1).indexOf(control) >= 0, experimentNames(1).join(", "));
            evolution.perExperiment = false;
            verify(names().indexOf("wish_2_9." + recorded) >= 0, names().join(", "));

            const resultsPath = copy + "/analysis/results.csv";
            const results = TestFiles.readText(resultsPath);
            const rows = results.split("\n");
            const header = rows[0].split(",");
            const chi = header.indexOf("fit_result.reduced_chi_square");
            const success = header.indexOf("fit_result.success");
            verify(chi >= 0 && success >= 0 && rows.length === 3 && rows[2] === "", rows.join(" | "));
            const absent = () => experimentNames(0).indexOf(recorded) < 0 && experimentNames(1).indexOf(recorded) < 0 && experimentNames(1).indexOf(control) < 0;

            // Another program fits the series again while this session stays open: the point's results row is another
            // run's now (its chi-square differs), its bank rows unchanged. This session accepted the first run, so
            // its picker reads no bank value of the second; reading the results again takes the second whole.
            const refit = rows[1].split(",");
            refit[chi] = String(Number(refit[chi]) * 1.5);
            verify(TestFiles.writeText(resultsPath, [rows[0], refit.join(","), ""].join("\n")));
            verify(absent(), `a point published again elsewhere gives ${recorded} no column from the new run`);
            open(TestFiles.url(copy));
            verify(experimentNames(1).indexOf(recorded) >= 0, `the run read again lists ${recorded}`);
            verify(TestFiles.writeText(resultsPath, results));
            open(TestFiles.url(copy));

            // Refused: the point's row as the series writes a refusal, its bank rows unchanged.
            const cells = rows[1].split(",");
            cells[chi] = "nan";
            cells[success] = "False";
            verify(TestFiles.writeText(resultsPath, [rows[0], cells.join(","), ""].join("\n")));
            open(TestFiles.url(copy));
            verify(absent(), `a refused point gives ${recorded} no curve`);

            // Another program publishes the completed point while this session stays open: its index still holds the
            // refusal, so changing the picker lists no column the curve cannot draw yet.
            verify(TestFiles.writeText(resultsPath, results));
            verify(absent(), `a point this session has not taken gives ${recorded} no curve yet`);

            // Interrupted: the point's row written without its line break.
            verify(TestFiles.writeText(resultsPath, rows[0] + "\n" + rows[1]));
            open(TestFiles.url(copy));
            verify(absent(), `an unfinished point row gives ${recorded} no curve`);

            // A missing value in the completed point's bank row, an empty value and uncertainty: wish_2_9 has no curve
            // of it, while wish_1_10's value and wish_2_9's control column keep theirs.
            verify(TestFiles.writeText(resultsPath, results));
            const banksPath = copy + "/analysis/results_experiments.csv";
            const banks = TestFiles.readText(banksPath);
            const bankRows = banks.split("\n");
            const column = bankRows[0].split(",").indexOf(recorded);
            verify(column >= 0, bankRows[0]);
            const marked = bankRows.map(line => {
                const row = line.split(",");
                if (row[1] !== "wish_2_9")
                    return line;
                row[column] = "";
                row[column + 1] = "";
                return row.join(",");
            });
            verify(TestFiles.writeText(banksPath, marked.join("\n")));
            open(TestFiles.url(copy));
            verify(experimentNames(1).indexOf(recorded) < 0, `wish_2_9's missing ${recorded} value has no curve`);
            verify(experimentNames(1).indexOf(control) >= 0, `the completed point still gives ${control} its curve`);
            verify(experimentNames(0).indexOf(recorded) >= 0, `wish_1_10 keeps its ${recorded} value`);

            // The phase link wish_2_9 disables: its scale has no curve there, though its rows hold one.
            verify(TestFiles.writeText(banksPath, banks));
            open(TestFiles.url(copy));
            const scale = experimentNames(1).find(name => name.startsWith("linked_structure.") && name.endsWith(".scale"));
            verify(scale !== undefined, experimentNames(1).join(", "));
            const linked = TestFiles.readText(file);
            const disabled = linked.replace("_linked_structure.scale\nncaf 36.15453()", "_linked_structure.scale\n_linked_structure.enabled\nncaf 36.15453 false");
            verify(disabled !== linked, "the fixture's link loop");
            verify(TestFiles.writeText(file, disabled));
            open(TestFiles.url(copy));
            verify(experimentNames(1).indexOf(scale) < 0, `wish_2_9 has no curve of ${scale}`);
            evolution.perExperiment = false;
            verify(names().indexOf("wish_2_9." + scale) < 0, names().join(", "));

            // The data folder moved away: the project opens with the missing-folder notice, the list keeps the planned
            // parameters and lists nothing from the rows it cannot check.
            const moved = TestFiles.readText(analysis).replace(/^_sequential_fit\.data_dir .*$/m, `_sequential_fit.data_dir "${data}-moved"`);
            verify(TestFiles.writeText(analysis, moved));
            Session.closeProject();
            verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
            tryVerify(() => Session.project.missingDataFolder !== "", 10000, "the missing-folder notice");
            tryVerify(() => evolution !== null && evolution.series, 5000);
            verify(experimentNames(1).length > 0, "the planned parameters");
            verify(experimentNames(1).indexOf(control) < 0 && experimentNames(1).indexOf(recorded) < 0, experimentNames(1).join(", "));
        }
    }
}
