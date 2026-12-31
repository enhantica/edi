// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// A magnetic mode's Site column names the atom site it moves as the structure spells its element. ISODISTORT writes
// the parent site labels in capitals (HO, NI in the Ho2BaNiO5 example), and reading the species from the case of that
// label gave H and N (the owner, 2026-12-11).
TestCase {
    name: "ModeSiteFromAtomSite"

    function cleanupTestCase() {
        Session.closeProject();
    }

    function test_sites_spelled_as_their_elements() {
        verify(FixedExamples.fixture(Session, "pd-neut-cwl_ho2banio5-d1b"), Session.lastError);
        const project = Session.project;
        let modes = null;
        for (let i = 0; i < project.structures.count && !modes; ++i) {
            project.currentStructureIndex = i;
            const candidate = project.currentStructure ? project.currentStructure.symmetryModes : null;
            if (candidate && candidate.count > 0)
                modes = candidate;
        }
        verify(modes, "the example has a structure with magnetic modes");
        const sites = new Set();
        for (let row = 0; row < modes.count; ++row)
            sites.add(modes.text(row, "site"));
        compare([...sites].sort().join(","), "Ho,Ni", "the modes move Ho and Ni");
    }
}
