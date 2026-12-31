// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// The results of several single crystals fitted together start with the row of all datasets, with the R factors the
// project stores for the whole fit; the results of one crystal alone have no such row (edi ADR-0045).
Item {
    id: root

    width: 1300
    height: 800

    Repeater {
        id: rows

        model: Session.project ? Session.project.fit.results.agreement : null

        Item {
            required property var model
        }
    }

    TestCase {
        name: "JointCrystalFactors"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }
        function test_the_first_row_data() {
            return [
                {tag: "six crystals", project: "sc-neut-tof_taurine-senju", datasets: 6},
                {tag: "one crystal", project: "sc-neut-cwl_tb2ti2o7-heidi", datasets: 1}
            ];
        }
        function test_the_first_row(row) {
            const folder = TestFiles.copyFolder(ApplicationInfo.localPath(ExampleRoots.fixedUrl(`${row.project}/project`)));
            verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null && !Session.project.calculating, 60000);
            const fit = Session.project.fit;
            fit.start();
            tryVerify(() => !fit.running && rows.count > 0, 240000);
            tryVerify(() => Session.save(), 30000, Session.lastError);
            const joint = row.datasets > 1;
            compare(rows.count, row.datasets + (joint ? 1 : 0));
            const first = rows.itemAt(0).model;
            compare(first.label === "All datasets", joint);
            compare(first.place, joint ? -1 : 0);
            if (!joint)
                return;
            const stored = TestFiles.readText(folder + "/analysis/results.edi") + TestFiles.readText(folder + "/analysis/analysis.edi");
            for (const [at, name] of ["prof_r_factor", "prof_wr_factor"].entries()) {
                const value = Number(new RegExp(`^_fit_result\\.${name}\\s+(\\S+)`, "m").exec(stored)[1]);
                verify(Math.abs(Number(first.values[at]) - 100 * value) < 0.01, `${name}: ${first.values[at]} for ${value}`);
            }
            verify(first.values.slice(2).every(text => text === ""), first.values.join("|"));
            compare(first.values.length, rows.itemAt(1).model.values.length);
        }
    }
}
