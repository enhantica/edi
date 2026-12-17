// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The bonds, the cell edges and the axes' shafts draw through cylinder meshes with the same fixed settings and one
// material. On some Windows Direct3D 11 drivers a mesh whose detail followed the atom count was refused
// ("Failed to create input layout") while the shafts' fixed one drew.
Item {
    id: root

    width: 600
    height: 500

    StructureView {
        id: view

        anchors.fill: parent
        structure: Session.project ? Session.project.currentStructure : null
        options: Session.project ? Session.project.structureViewOptions : null
    }

    TestCase {
        name: "StructureOneCylinderMesh"
        when: windowShown

        function test_bonds_edges_and_shafts_share_the_mesh() {
            verify(Session.createProject("cylinders", ""));
            ApplicationInfo.dropProject({
                "hasUrls": true,
                "urls": [Qt.resolvedUrl("structure_cylinders/hocro3.cif")],
                "accept": () => {}
            });
            tryCompare(Session.project.structures, "count", 1, 20000);
            tryVerify(() => view.current, 60000);
            const options = Session.project.structureViewOptions;
            options.cell = true;
            options.bonds = true;
            options.axes = true;
            tryVerify(() => view.cellEdgeCount === 12 && view.bondCount > 0, 10000, "the cell edges and bonds are drawn");
            const cylinders = findChild(view, "structure.view.cylindersModel");
            const shafts = findChild(view, "structure.view.triad.shaftsModel");
            verify(cylinders && shafts, "both models exist");
            const table = findChild(view, "structure.view.cylinders");
            compare(table.count, 2 * view.bondCount + view.cellEdgeCount, "each bond's two halves and each edge are instances");
            for (const model of [cylinders, shafts]) {
                compare(model.geometry.segments, 16, "fixed segments");
                compare(model.geometry.rings, 1);
                compare(model.geometry.radius, 1);
                compare(model.geometry.length, 1);
            }
            compare(cylinders.materials.length, 1);
            verify(cylinders.materials[0] === shafts.materials[0], "the shafts' material");
        }
    }
}
