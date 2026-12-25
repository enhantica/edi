// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Structure > Settings holds no copy of a structure view toolbar control: the atom view, labels, bonds, polyhedra,
// the cell, moments and axes switch only on the toolbar. Appearance keeps what the toolbar lacks, and the Polyhedra group shows
// while the toolbar draws polyhedra (the owner, 2026-11-16 and 2026-12-11).
Item {
    id: root

    width: 1400
    height: 900

    TestCase {
        name: "AppearanceNoToolbarCopies"
        when: windowShown

        Component {
            id: settingsComponent
            Column {
                property alias appearance: appearance
                property alias polyhedra: polyhedra
                width: 400
                AppearanceGroup {
                    id: appearance
                    options: Session.project ? Session.project.structureViewOptions : null
                    structure: Session.project ? Session.project.currentStructure : null
                }
                PolyhedraGroup {
                    id: polyhedra
                    options: Session.project ? Session.project.structureViewOptions : null
                }
            }
        }

        function cleanupTestCase() {
            Session.closeProject();
        }

        function test_settings_keep_only_what_the_toolbar_lacks() {
            verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_ho2banio5-d1b/project")), Session.lastError);
            const settings = createTemporaryObject(settingsComponent, root);
            verify(settings);
            for (const name of ["labels", "bonds", "polyhedra", "cell", "moments", "axes", "atomView"])
                compare(findChild(settings.appearance, `structure.appearance.${name}`), null, `${name} is the toolbar's alone`);
            for (const name of ["atomScale", "momentView", "momentScale"])
                verify(findChild(settings.appearance, `structure.appearance.${name}`), `${name} stays in Appearance`);
        }

        function test_polyhedra_settings_follow_the_toolbar_switch() {
            verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_ho2banio5-d1b/project")), Session.lastError);
            const options = Session.project.structureViewOptions;
            const settings = createTemporaryObject(settingsComponent, root);
            const drawn = options.polyhedra;
            options.polyhedra = false;
            verify(!settings.polyhedra.visible, "no polyhedra settings while none are drawn");
            options.polyhedra = true;
            verify(settings.polyhedra.visible, "the polyhedra settings while the toolbar draws them");
            options.polyhedra = drawn;
        }
    }
}
