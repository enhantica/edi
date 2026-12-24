// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQml.Models
import QtTest

import edi.app

// A structure whose text names its space group and gives no setting code. The groups, numbers and settings are those
// of International Tables A: F d -3 m is No. 227 with origin choices 1 and 2; P 21/c is No. 14 with unique axis b
// or a; the short P 3 m may be No. 156 (P 3 m 1) or No. 157 (P 3 1 m).
Item {
    id: root

    width: 720
    height: 200

    SpaceGroupGroup {
        id: group
    }
    Instantiator {
        id: sites
        model: group.structure ? group.structure.atomSites : null
        delegate: QtObject {
            required property ParameterItem fractX
            required property ParameterItem fractY
            required property ParameterItem fractZ
        }
    }

    TestCase {
        name: "SpaceGroupOpenSetting"
        when: windowShown

        function init() {
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/space_group_open_setting")), "The project opens");
        }
        function cleanup() {
            group.structure = null;
            Session.closeProject();
        }
        function show(id) {
            const project = Session.project;
            for (let i = 0; project.structureAt(i); ++i)
                if (project.structureAt(i).name === id)
                    group.structure = project.structureAt(i);
            verify(group.spaceGroup !== null, "The structure has a space group");
            compare(group.spaceGroup.coordSystemCode, "", "The file gives no setting code");
        }
        function codeBox() {
            return findChild(group, "spaceGroup.coordSystemCode");
        }
        function choose(code) {
            const index = codeBox().find(code);
            verify(index >= 0, "The code is offered");
            codeBox().activated(index);
            tryCompare(group.spaceGroup, "coordSystemCode", code, 5000, "The chosen code is taken");
        }
        function coordinates() {
            const all = [];
            for (let i = 0; i < sites.count; ++i)
                all.push([sites.objectAt(i).fractX.value, sites.objectAt(i).fractY.value, sites.objectAt(i).fractZ.value]);
            return all;
        }

        function test_origin_choice_can_be_picked() {
            show("origin");
            compare(group.spaceGroup.itNumber, 227, "The name gives its group number");
            compare(Array.from(group.spaceGroup.codes), ["1", "2"], "Both origin choices are offered");
            verify(codeBox().enabled, "A code can be picked");
            compare(codeBox().displayText, "", "No code is shown before one is picked");
            choose("2");
            compare(group.spaceGroup.nameHM, "F d -3 m", "The name stays");
            compare(group.spaceGroup.crystalSystem, "cubic", "The crystal system is known");
            // The file's coordinates are those of origin choice 2, so none of them moves.
            compare(coordinates(), [[0.5, 0.5, 0.5], [0, 0, 0], [0.33, 0.125, 0.125], [0.375, 0.375, 0.375]], "The coordinates stay as the file gives them");
        }
        function test_short_monoclinic_name_can_be_completed() {
            show("axis");
            compare(group.spaceGroup.itNumber, 14, "The name gives its group number");
            verify(codeBox().enabled, "A code can be picked");
            choose("b1");
            compare(group.spaceGroup.nameHM, "P 1 21/c 1", "The code completes the name");
            compare(group.spaceGroup.itNumber, 14, "The number stays");
        }
        // No code tells the two groups apart, and an unknown name has none.
        function test_no_codes_without_one_group_data() {
            return [
                {
                    tag: "shared"
                },
                {
                    tag: "unknown"
                }
            ];
        }
        function test_no_codes_without_one_group(data) {
            show(data.tag);
            verify(!group.spaceGroup.hasItNumber, "A name without one group gives no number");
            compare(group.spaceGroup.codes.length, 0, "No codes are offered");
            verify(!codeBox().enabled, "The code box is off");
        }
    }
}
