// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Without measured data nothing can be fitted: the parameter table has no Free column, neither its header nor its
// boxes, and both come with the first data (edi ADR-0046).
Item {
    id: root

    width: 900
    height: 900

    readonly property url cif: Qt.resolvedUrl("../../../app/tutorials/files/lbco.cif")
    readonly property url measuredData: Qt.resolvedUrl("../../../app/tutorials/files/hrpt.xye")

    ParametersGroup {
        id: parameters

        width: 700
        tableViewportHeight: 800
        project: Session.project
    }

    // Loading over a calculated range asks first, and so may the file.
    Connections {
        target: Session.project
        function onOneWayAsked(question) {
            Qt.callLater(() => Session.project.answerOneWay(question, true));
        }
        function onDataLoadQuestionChanged() {
            Qt.callLater(() => Session.project.applyDataLoadDefaults());
        }
    }

    TestCase {
        name: "ParametersFreeColumn"
        when: windowShown

        function cleanupTestCase() {
            Session.closeProject();
        }

        function test_the_header_comes_and_goes_with_its_boxes() {
            verify(Session.createProject("free-column", ""), Session.lastError);
            verify(Session.project.loadStructure(root.cif), Session.lastError);
            verify(Session.project.createExperiment());
            tryVerify(() => findChild(parameters, "parameters.free.0") !== null, 20000);
            const header = findChild(parameters, "parameters.freeHeader");
            const box = () => findChild(parameters, "parameters.free.0");
            verify(!Session.project.fit.measured);
            verify(!box().visible);
            verify(!header.visible, "no header over a column that is gone");
            verify(!header.pressArea.visible, "and nothing to click in its place");

            verify(Session.project.loadData(0, root.measuredData), Session.lastError);
            tryVerify(() => Session.project.fit.measured, 60000);
            tryVerify(() => header.visible && header.width > 0, 10000);
            verify(header.pressArea.visible && header.pressArea.enabled);
            tryVerify(() => box() !== null && box().visible && box().width > 0, 10000);
        }
    }
}
