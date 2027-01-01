// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// A project that closes lets its experiment go before the rows and groups that show it: they read nothing from it then.
TestCase {
    id: test

    name: "RowOutlivesItsExperiment"
    when: windowShown
    visible: true
    width: 400
    height: 800

    Component {
        id: fileCell
        InstrumentFileCell {
            width: 120
            holds: true
        }
    }
    Component {
        id: fileArrow
        InstrumentFileCell {
            width: 40
            holds: true
            arrowOnly: true
        }
    }
    Component {
        id: source
        ScatteringSourceGroup {}
    }
    Component {
        id: peak
        PeakGroup {}
    }
    Component {
        id: range
        MeasuredRangeGroup {}
    }

    function cleanup() {
        Session.closeProject();
    }
    function test_nothing_is_read_from_a_gone_experiment_data() {
        return [
            {
                tag: "instrument file",
                shown: fileCell
            },
            {
                tag: "instrument file, arrow only",
                shown: fileArrow
            },
            {
                tag: "scattering source",
                shown: source
            },
            {
                tag: "peak",
                shown: peak
            },
            {
                tag: "measured range",
                shown: range
            }
        ];
    }
    function test_nothing_is_read_from_a_gone_experiment(row) {
        verify(Session.openProject(Qt.resolvedUrl("../../../" + ExampleRoots.fixed("") + "pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        tryVerify(() => !Session.project.calculating, 60000);
        const shown = createTemporaryObject(row.shown, test, {
            experiment: Session.project.currentExperiment
        });
        verify(shown);
        wait(50);
        failOnWarning(/TypeError|ReferenceError/);
        shown.experiment = null;
        wait(50);
        for (const name of ["loadInstrument", "instrument"]) {
            const button = findChild(shown, `.${name}.-1`);
            verify(!button?.visible, `${name} shows without an experiment`);
        }
    }
}
