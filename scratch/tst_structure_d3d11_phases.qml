// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Diagnostic: which structure view option makes Direct3D 11 refuse a pipeline.
Item {
    id: root

    width: 900
    height: 700

    StructureView {
        id: view

        anchors.fill: parent
        structure: Session.project ? Session.project.currentStructure : null
        options: Session.project ? Session.project.structureViewOptions : null
    }

    TestCase {
        name: "StructureD3D11Phases"
        when: windowShown

        property var base: null

        function phase(name, settings) {
            const options = Session.project.structureViewOptions;
            for (const key of ["bonds", "cell", "axes", "polyhedra", "showLabels", "showMoments"])
                options[key] = settings.indexOf(key) >= 0;
            console.log(`PHASE ${name} begin api=${GraphicsInfo.api}`);
            for (let i = 0; i < 30; ++i) {
                root.Window.window.requestUpdate();
                wait(50);
            }
            const image = grabImage(view);
            let differ = 0;
            if (base) {
                for (let x = 0; x < image.width; x += 3)
                    for (let y = 0; y < image.height; y += 3)
                        if (image.pixel(x, y) !== base.pixel(x, y))
                            ++differ;
            } else {
                base = image;
            }
            console.log(`PHASE ${name} end differ=${differ} atoms=${view.atomCount} bonds=${view.bondCount} edges=${view.cellEdgeCount} size=${image.width}x${image.height}`);
        }

        function test_phases() {
            verify(Session.openProject(Qt.resolvedUrl("../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            tryVerify(() => view.current, 60000);
            phase("none", []);
            phase("cell", ["cell"]);
            phase("bonds", ["bonds"]);
            phase("axes", ["axes"]);
            phase("polyhedra", ["polyhedra"]);
            phase("labels", ["showLabels"]);
            phase("moments", ["showMoments"]);
            phase("all", ["bonds", "cell", "axes", "polyhedra", "showLabels"]);
        }
    }
}
