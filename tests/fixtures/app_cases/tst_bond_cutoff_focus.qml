// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// Leaving a bond distance as it is keeps the rows of the bond rules, so the cell the user goes to next takes the keys.
Item {
    id: root

    width: 700
    height: 900

    GeomGroup {
        id: geometry
        structure: Session.project ? Session.project.currentStructure : null
    }

    TestCase {
        name: "BondCutoffFocus"
        when: windowShown

        function test_the_next_cell_takes_the_keys_data() {
            return [
                {
                    tag: "geom.min_bond_distance_cutoff"
                },
                {
                    tag: "geom.bond_distance_inc"
                }
            ];
        }
        function test_the_next_cell_takes_the_keys(data) {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), Session.lastError);
            tryVerify(() => findChild(geometry, "geom.bondRules.minDistance.0") !== null, 10000);
            const field = findChild(geometry, data.tag);
            field.forceActiveFocus();
            verify(field.activeFocus);
            const cell = findChild(geometry, "geom.bondRules.minDistance.0");
            cell.forceActiveFocus();
            wait(100);
            compare(findChild(geometry, "geom.bondRules.minDistance.0"), cell, "the row is kept");
            verify(cell.activeFocus);
        }
    }
}
