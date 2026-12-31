// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

Item {
    id: root

    readonly property url example: FixedExamples.fixtureSource("pd-neut-cwl_nio-d20_synthetic")

    TestCase {
        id: test
        name: "MagneticParentSettings"
        when: windowShown

        function init() {
            verify(Session.openProject(root.example), Session.lastError);
        }
        function cleanup() {
            Session.closeProject();
        }
        function replaceStructure(text) {
            const current = Session.project.structureAt(0);
            compare(Session.project.applyText(current.text.file, text), "");
            return Session.project.structureAt(0);
        }
        function test_symbol_only_parent_resolves_its_own_setting() {
            const text = Session.project.structureAt(0).text.text.replace(/^_parent_space_group\.(?:IT_number|transform_Pp_abc)\s+.*\n/gim, "");
            verify(!/^_parent_space_group\.IT_number\b/im.test(text), "The input declares the cubic parent by its symbol alone");
            const structure = replaceStructure(text);
            compare(structure.parentGroup.it_number, "225", "ADR-0078 uses the resolved number of the F m -3 m parent");
            compare(structure.parentGroup.transform_pp_abc, "");
            verify(structure.parentGroup.standard, "The cubic parent symbol identifies its standard setting");
        }
        function test_table_og_transform_names_its_reference_basis() {
            const before = Session.project.structureAt(0);
            verify(before.magneticGroup.og_setting.length > 0);
            verify(!before.magneticGroup.og_setting.includes("BNS reference"));
            const structure = replaceStructure(before.text.text.replace(/^[ \t]*\d+[ \t]+\S+[ \t]+OG[ \t]*$/m, ""));
            compare(structure.magneticGroup.og_setting, "");
            verify(structure.magneticGroup.table_og_setting.startsWith("BNS reference to OG"), structure.magneticGroup.table_og_setting);
        }
    }
}
