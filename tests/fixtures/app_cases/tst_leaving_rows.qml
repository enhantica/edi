// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// An Undo can replace every structure of the project, and a removal drop several datasets at once: the rows that are
// leaving are still read (the column widths read each row) and show their own values until they are gone.
Item {
    id: root

    width: 900
    height: 700

    readonly property url fixtures: Qt.resolvedUrl("../magnetic_k_set/")
    readonly property url wish: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project")
    // What each row gave whenever the list changed: a structure's mode families, a dataset's file.
    property var seen: []
    // The first and last row of each removal of experiments.
    property var leaving: []

    StructuresGroup {
        width: 640
        project: Session.project
    }
    Connections {
        target: Session.project ? Session.project.structures : null
        function onRowsRemoved() {
            root.readRows();
        }
        function onRowsInserted() {
            root.readRows();
        }
    }
    function readRows() {
        const structures = Session.project.structures;
        for (let row = 0; row < structures.count; ++row)
            seen.push(structures.item(row, "structure").modeFamilies.join());
    }

    Connections {
        target: Session.project ? Session.project.experiments : null
        // The rows still stand in the list, but their datasets have already left the project.
        function onRowsAboutToBeRemoved(parent, first, last) {
            root.leaving = root.leaving.concat([[first, last]]);
            root.readExperiments();
        }
        function onRowsRemoved() {
            root.readExperiments();
        }
        function onRowsInserted() {
            root.readExperiments();
        }
    }
    function readExperiments() {
        const experiments = Session.project.experiments;
        for (let row = 0; row < experiments.count; ++row) {
            const experiment = experiments.item(row, "experiment");
            seen.push(`${experiment.beamModeToken}|${experiment.dataFile}`);
        }
    }

    TestCase {
        name: "LeavingRows"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }
        function test_rows_stay_readable_through_undo() {
            verify(Session.openProject(root.fixtures + "gui/nio"), Session.lastError);
            const project = Session.project;
            const parents = root.fixtures + "published_same_star/parents/";
            verify(project.loadStructure(parents + "orbit_parent.edi"));
            verify(project.loadStructure(parents + "orbit_special.edi"));
            compare(project.currentStructure.setModeFamilies(["occ", "strain"]), "");
            verify(project.duplicateStructure());
            const known = ["", project.currentStructure.modeFamilies.join()];
            verify(known[1].length > 0);
            const count = project.structures.count;
            for (let round = 0; round < 20; ++round) {
                verify(project.duplicateStructure());
                wait(0);
                root.seen = [];
                project.undo();
                compare(project.structures.count, count);
                verify(root.seen.length > 0);
                for (const families of root.seen)
                    verify(known.includes(families), `A row read "${families}"`);
                wait(0);
            }
        }
        function test_banks_stay_readable_while_removed() {
            for (let round = 0; round < 5; ++round) {
                verify(Session.openProject(root.wish), Session.lastError);
                const project = Session.project;
                compare(project.experiments.count, 5);
                root.seen = [];
                root.readExperiments();
                const known = root.seen;
                root.seen = [];
                root.leaving = [];
                project.removeExperimentGroup(0);
                compare(project.experiments.count, 0);
                // The five banks leave in one step, so a list never shows some of them.
                compare(root.leaving, [[0, 4]]);
                compare(root.seen.length, 5, "every bank is read while it leaves");
                for (const read of root.seen)
                    verify(known.includes(read), `A row read "${read}"`);
                Session.closeProject();
            }
        }
    }
}
