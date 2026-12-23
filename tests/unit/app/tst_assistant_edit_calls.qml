// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import AssistantEditCalls 1.0

// The calls are written by hand. A refused call is known by the words that name its fault; the limit of an id or a
// path is 256 bytes of UTF-8. The example's file has length_a 3.88 and the ADP of La, both free.
TestCase {
    name: "AssistantEditCalls"

    AssistantEditCaller {
        id: caller
    }

    function refused(tool, given, words) {
        const result = caller.call(tool, given);
        verify(result.refusal.indexOf(words) >= 0, given.slice(0, 120) + " <- " + result.refusal);
        compare(result.made, false);
        compare(result.value, 3.88);
        compare(result.free, true);
    }
    function relations(aliases, constraints) {
        return '{"aliases": ' + aliases + ', "constraints": ' + constraints + '}';
    }
    function aliasAt(path) {
        return relations('[{"id": "a", "path": "' + path + '"}]', "[]");
    }
    function constraint(row) {
        return relations('[{"id": "a", "path": "nowhere"}]', "[" + row + "]");
    }
    function values(rows) {
        return '{"values": ' + rows + '}';
    }
    function valueAt(path) {
        return values('[{"path": "' + path + '", "value": 3.9}]');
    }

    function test_relation_rows_refused() {
        refused("add_relations", relations("[]", "[]"), "relation batch");
        refused("add_relations", relations("{}", "[]"), "relation batch");
        refused("add_relations", relations('["a"]', "[]"), "alias row");
        refused("add_relations", relations('[{"id": "a", "name": "nowhere"}]', "[]"), "action field");
        refused("add_relations", relations('[{"id": 1, "path": "nowhere"}]', "[]"), "relation text");
        refused("add_relations", aliasAt(""), "relation text");
        refused("add_relations", aliasAt("a\\u0000b"), "relation text");
        refused("add_relations", aliasAt("b".repeat(257)), "relation text");
        refused("add_relations", aliasAt("é".repeat(129)), "relation text");
        refused("add_relations", constraint('"t"'), "constraint row");
        refused("add_relations", constraint('{"id": "t", "expression": "", "enabled": true}'), "relation text");
        refused("add_relations", constraint('{"id": "t", "expression": "a = b", "enabled": "yes"}'), "enabled must be boolean");
    }

    // 256 bytes are within the limit and an expression has none: the project's own check then finds no such path.
    function test_relation_texts_within_the_limit() {
        const expression = "a = " + "b + ".repeat(100) + "b";
        refused("add_relations", aliasAt("é".repeat(128)), "aliases[0].path");
        refused("add_relations", constraint('{"id": "t", "expression": "' + expression + '", "enabled": true}'), "aliases[0].path");
    }

    function test_parameter_rows_refused() {
        refused("set_parameters", values("[]"), "nonempty array");
        refused("set_parameters", values("{}"), "nonempty array");
        refused("set_parameters", values("[3.9]"), "Invalid native parameter batch");
        refused("set_parameters", values('[{"path": "structure.cell.length_a", "free": false}]'), "action field");
        refused("set_parameters", values('[{"path": 3, "value": 3.9}]'), "parameter path");
        refused("set_parameters", valueAt(""), "parameter path");
        refused("set_parameters", valueAt("b".repeat(257)), "Invalid native parameter path");
        refused("set_parameters", valueAt("é".repeat(129)), "Invalid native parameter path");
        refused("set_parameters", valueAt("é".repeat(128)), "Unknown parameter path");
        refused("set_parameters", values('[{"path": "structure.cell.length_a", "value": "3.9"}]'), "value must be finite");
        refused("set_free", '{"flags": [{"path": "structure.cell.length_a", "free": 0}]}', "flag must be boolean");
        refused("set_free", '{"flags": [{"path": "structure.cell.length_a", "value": 3.9}]}', "action field");
    }

    // Every row is read before the project is asked: the aliases before the constraints, the earlier row first, a
    // path before its value, and whether a constraint is enabled before its texts.
    function test_first_fault_is_named() {
        refused("add_relations", relations('[{"id": "", "path": "nowhere"}]', '["t"]'), "relation text");
        refused("add_relations", relations("[]", '[{"id": "", "expression": "a = b", "enabled": 1}]'), "enabled must be boolean");
        refused("set_parameters", values('[{"path": "", "value": "x"}]'), "Invalid native parameter path");
        refused("set_parameters", values('[{"path": "nowhere", "value": "x"}, {"path": "", "value": 1}]'), "value must be finite");
        refused("set_parameters", values('[{"path": "nowhere", "value": 1}, {"path": "", "value": 1}]'), "Invalid native parameter path");
    }

    function test_value_is_set() {
        const result = caller.call("set_parameters", valueAt("structure.cell.length_a"));
        compare(result.refusal, "");
        compare(result.made, true);
        compare(result.value, 3.9);
        compare(result.free, true);
        compare(result.before, "");
    }

    function test_flags_are_set_and_reported() {
        const result = caller.call("set_free", '{"flags": [{"path": "structure.atom_sites[La].adp_iso", "free": false}, {"path": "structure.cell.length_a", "free": false}]}');
        compare(result.refusal, "");
        compare(result.made, true);
        compare(result.value, 3.88);
        compare(result.free, false);
        compare(result.before, "lbco.atom_site.La.adp_iso free|lbco.cell.length_a free");
    }

    function test_another_action_makes_no_edit() {
        const result = caller.call("run_fit", "{}");
        compare(result.refusal, "");
        compare(result.made, false);
        compare(result.value, 3.88);
    }
}
