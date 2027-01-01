// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A scan fitted again replaces its results while the user goes through its datasets: each is shown, and none is refused.
TestCase {
    id: test

    property string refusal: ""
    property int chosen: 0

    name: "ScanChooseWhileFitting"
    when: windowShown

    Connections {
        target: Session.project
        function onRefused(message: string): void {
            test.refusal = test.refusal || message;
        }
    }

    function cleanup() {
        tryVerify(() => !Session.project.fit.running, 60000);
        Session.closeProject();
    }

    function fits() {
        tryVerify(() => Session.project.fit.available && !Session.project.calculating, 60000, Session.project.fit.unavailableReason);
        Session.project.fit.start();
        verify(Session.project.fit.running, Session.project.fit.unavailableReason);
    }

    function test_choosing_while_it_is_fitted_again_data() {
        return ["sequential", "independent", "joint"].map(mode => ({
                    tag: mode
                }));
    }
    function test_choosing_while_it_is_fitted_again(data) {
        const copy = TestFiles.copyFolder(ApplicationInfo.localPath(Qt.resolvedUrl("../projects/pd-neut-cwl_cosio-d20_scan-3f/project")));
        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        const project = Session.project;
        project.analysis.fittingMode = data.tag;
        fits();
        tryVerify(() => !project.fit.running, 120000);
        const count = project.fit.scanFitted;
        refusal = "";
        chosen = 0;
        fits();
        // The run is short, and its end waits for the dataset chosen last.
        while (project.fit.running && chosen < 100) {
            project.currentExperimentIndex = ++chosen % count;
            wait(5);
        }
        verify(chosen > 5, `${chosen}`);
        tryVerify(() => !project.calculating, 60000);
        compare(refusal, "");
    }
}
