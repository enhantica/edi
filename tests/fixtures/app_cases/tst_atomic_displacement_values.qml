// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

Item {
    id: root

    width: 720
    height: 420

    AtomSiteAdpGroup {
        id: group
        width: root.width
        structure: Session.project ? Session.project.structureAt(0) : null
    }

    TestCase {
        name: "AtomicDisplacementValues"
        when: windowShown

        function cell() {
            return findChild(group, "atomSiteAdp.iso.1");
        }

        function setType(type) {
            group.adps.setType(1, type);
            tryVerify(() => findChild(group, "atomSiteAdp.type.1")?.currentText === type);
        }

        function initTestCase() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_y2o3-spodi"), Session.lastError);
            tryVerify(() => cell() !== null);
        }

        function cleanupTestCase() {
            Session.closeProject();
        }

        function test_display_and_convert_isotropic_values() {
            compare(cell().text, "");
            verify(cell().readOnly);
            setType("Biso");
            tryVerify(() => cell() && Math.abs(Number(cell().text) - 0.4998) < 0.001);
            verify(!cell().readOnly);
            for (const type of ["Bani", "Uani"]) {
                setType(type);
                tryVerify(() => cell() && cell().text !== "");
                verify(cell().readOnly);
            }
            setType("beta");
            tryCompare(cell(), "text", "");
            verify(cell().readOnly);
        }
    }
}
