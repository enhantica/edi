// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app

ApplicationWindow {
    id: window
    width: 900
    height: 700
    visible: true

    Component {
        id: popupFactory
        MagneticPopup {}
    }

    TestCase {
        id: test
        name: "MagneticPopupTeardown"
        when: windowShown
        property var popup: null

        function cleanup() {
            if (popup !== null)
                popup.close();
            popup = null;
            Session.closeProject();
        }

        function test_extra_arm_survives_project_loss_without_type_error() {
            const example = Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project");
            verify(Session.openProject(example), "The popup starts with a real magnetic project");
            const project = Session.project;
            popup = popupFactory.createObject(window.contentItem, {
                project: project,
                structure: project.structureAt(0),
                structureIndex: 0,
                initialMembers: ["1/2,1/2,1/2", "1/2,0,0"]
            });
            verify(popup !== null, "The production popup is instantiated");
            popup.open();
            tryVerify(() => findChild(popup.contentItem, "magnetic.kChip.1") !== null, 3000, "The nonempty extra-arm delegate is present before project loss");

            failOnWarning(/TypeError.*magneticArms/);
            popup.project = null;
            compare(popup.extraArms.length, 1, "The extra arm remains mounted during teardown");
            compare(popup.starArms.length, 0, "The primary arm adapter handles the missing project");
        }
    }
}
