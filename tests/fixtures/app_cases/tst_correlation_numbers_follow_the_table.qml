// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// With the names hidden, a correlation tick's number is the one the Analysis table prints beside that parameter,
// whatever the table's filters show; a parameter the table hides has no number.
Item {
    id: root

    width: 1400
    height: 900

    readonly property url lbco: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")

    ParametersGroup {
        id: parameters

        width: 700
        tableViewportHeight: 800
        project: Session.project
    }

    CorrelationChart {
        id: chart

        x: 720
        width: 660
        height: 660
        project: Session.project
    }

    TestCase {
        name: "CorrelationNumbersFollowTheTable"
        when: windowShown

        // The number the table prints beside the parameter, read from its shown rows; "" when none shows it.
        function printed(parameter) {
            for (let row = 0; row < 500; ++row) {
                const shown = findChild(parameters, `parameters.row.${row}`);
                if (shown === null)
                    return "";
                if (shown.parameter === parameter)
                    return String(row + 1);
            }
            return "";
        }

        function test_numbers_follow_the_table_filters() {
            verify(Session.openProject(root.lbco), Session.lastError);
            const project = Session.project;
            tryVerify(() => !project.calculating, 60000);
            if (!chart.available) {
                tryVerify(() => project.fit.available, 30000);
                project.fit.start();
                tryVerify(() => !project.fit.running, 120000);
            }
            tryVerify(() => chart.labels.length >= 2, 10000);
            verify(!chart.namesShown);
            // The table's own rows, as it filters them.
            const rows = findChild(parameters, "parameters.list").sourceModel;
            verify(rows !== null);

            // The parameter furthest down the unfiltered table, so filtering renumbers it.
            let last = 0;
            for (let i = 1; i < chart.labels.length; ++i) {
                if (rows.rowOf(project.parameterNamed(chart.labels[i])) > rows.rowOf(project.parameterNamed(chart.labels[last])))
                    last = i;
            }
            const parameter = project.parameterNamed(chart.labels[last]);
            verify(parameter !== null);
            verify(Number(chart.numbers[last]) > 1);

            rows.nameFilter = parameter.path;
            tryVerify(() => printed(parameter) === "1", 5000);
            compare(chart.numbers[last], "1");
            for (let i = 0; i < chart.labels.length; ++i)
                compare(chart.numbers[i], printed(project.parameterNamed(chart.labels[i])), chart.labels[i]);
            compare(chart.edgeText(last), "1");

            rows.nameFilter = "";
            tryVerify(() => printed(parameter) !== "1", 5000);
            for (let i = 0; i < chart.labels.length; ++i)
                compare(chart.numbers[i], String(rows.rowOf(project.parameterNamed(chart.labels[i])) + 1), chart.labels[i]);
        }
    }
}
