// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// The parameters table keeps the s.u. of a fitted value when its Free mark is taken away, also in the project saved
// and opened again, until another value is typed or the parameter is freed for a new fit.
Item {
    id: root

    width: 900
    height: 900

    ParametersGroup {
        id: parameters

        width: 880
        tableViewportHeight: 860
        project: Session.project
    }

    TestCase {
        name: "SuAfterFixing"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        // What the row of `path` shows in its s.u. cell; null while no row shows it.
        function su(path) {
            for (let row = 0; row < 500; ++row) {
                const shown = findChild(parameters, `parameters.row.${row}`);
                if (shown === null)
                    return null;
                if (shown.parameter?.path === path)
                    return String(findChild(parameters, `parameters.su.${row}`).number);
            }
            return null;
        }

        function test_su_stays_with_the_fitted_value() {
            verify(Session.openProject(FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")), Session.lastError);
            tryVerify(() => !Session.project.calculating && Session.project.fit.available, 60000);
            Session.project.fit.start();
            tryVerify(() => !Session.project.fit.running, 120000);
            const fitted = Session.project.parameterNamed("lbco.cell.length_a");
            verify(fitted !== null && fitted.free);
            const path = fitted.path;
            tryVerify(() => su(path), 10000);
            const shown = su(path), value = fitted.fileValue;
            // Tied to it by symmetry: the file gives it no s.u., nor does a cell.
            const tied = () => Session.project.parameterNamed("lbco.cell.length_b");
            compare(tied().fileSu, "");

            fitted.free = false;
            tryVerify(() => !Session.project.calculating, 30000);
            compare(su(path), shown);
            compare(fitted.fileValue, value);
            compare(tied().fileSu, "");

            const folder = StandardPaths.writableLocation(StandardPaths.TempLocation) + `/edi-su-after-fixing-${Date.now()}`;
            verify(Session.saveAs(folder), Session.lastError);
            Session.closeProject();
            verify(Session.openProject(folder), Session.lastError);
            tryVerify(() => !Session.project.calculating, 60000);
            const opened = Session.project.parameterNamed("lbco.cell.length_a");
            verify(!opened.free);
            tryCompare(opened, "fileSu", shown);
            tryVerify(() => su(path) === shown, 10000);
            compare(opened.fileValue, value);
            compare(tied().fileSu, "");

            opened.value = opened.value + 0.01;
            tryVerify(() => su(path) === "", 10000);
        }
    }
}
