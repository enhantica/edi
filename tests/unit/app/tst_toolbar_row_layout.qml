// SPDX-License-Identifier: BSD-3-Clause
import QtTest
import edi.app

// Which controls the row above a chart shows and where they stand (ToolbarRow.layout), asked by hand without a chart.
TestCase {
    name: "ToolbarRowLayout"

    // Two neighbours of one group are 2 apart, two of different groups 10, and the More button is 20 wide. It stands
    // in a group of its own at the end, so it takes 30. Every expected place is worked out from these by hand.
    function placed(units, left, right) {
        const row = ToolbarRow.layout(units, left, right, 2, 10, 20);
        return {shown: Array.from(row.shown), x: Array.from(row.x), more: row.more, moreX: row.moreX};
    }
    function control(name, width, group, properties) {
        return Object.assign({name: "chart.toolbar." + name, width: width, group: group, movable: true}, properties);
    }
    // The left edges of the controls shown.
    function places(row) {
        return row.x.filter((at, index) => row.shown[index]);
    }

    function test_a_row_that_fits_is_centred() {
        // 30 + 2 + 40 + 10 + 50 = 132 in a room of 200: 34 is left on each side.
        const row = placed([control("hover", 30, "display"), control("legend", 40, "display"),
                            control("reset", 50, "navigation")], 100, 300);
        compare(row.shown, [true, true, true]);
        compare(row.more, false);
        compare(places(row), [134, 166, 216]);
    }
    function test_a_row_that_cannot_shrink_starts_at_the_left_edge() {
        const row = placed([control("rows", 300, "other", {movable: false})], 15, 100);
        compare(row.shown, [true]);
        compare(row.more, false);
        compare(places(row), [15]);
    }
    function test_the_least_important_control_leaves_first() {
        // All three need 30 + 10 + 40 + 10 + 50 = 140. Without the first, 40 + 10 + 50 + 30 = 130 of the room of 136.
        const row = placed([control("hover", 30, "display"), control("quantity", 40, "data"),
                            control("reset", 50, "navigation")], 100, 236);
        compare(row.shown, [false, true, true]);
        compare(row.more, true);
        compare(places(row), [103, 153]);
        compare(row.moreX, 213);
    }
    function test_of_two_equal_controls_the_right_one_leaves() {
        // Neither name is in the order of importance. Both need 90; one and the More button need 70 of 80.
        const row = placed([control("first", 40, "one"), control("second", 40, "two")], 0, 80);
        compare(row.shown, [true, false]);
        compare(row.more, true);
        compare(places(row), [5]);
        compare(row.moreX, 55);
    }
    function test_a_control_kept_in_more_stays_there() {
        // 50 + 30 = 80 in a room of 1000.
        const row = placed([control("legend", 40, "display", {inMore: true}), control("reset", 50, "navigation")], 0, 1000);
        compare(row.shown, [false, true]);
        compare(row.more, true);
        compare(places(row), [460]);
        compare(row.moreX, 520);
    }
    function test_a_control_that_cannot_move_is_never_in_more() {
        const row = placed([control("rows", 40, "other", {movable: false, inMore: true})], 0, 100);
        compare(row.shown, [true]);
        compare(row.more, false);
        compare(places(row), [30]);
    }
    function test_a_control_that_fits_again_comes_back() {
        // The first leaves, then the wide one. With the wide one gone, 10 + 10 + 20 + 30 = 70 of 140 holds the first.
        const row = placed([control("hover", 10, "display"), control("quantity", 100, "data"),
                            control("reset", 20, "navigation")], 0, 140);
        compare(row.shown, [true, false, true]);
        compare(row.more, true);
        compare(places(row), [35, 55]);
        compare(row.moreX, 85);
    }
    function test_a_group_of_three_keeps_two_or_none_data() {
        // Two of the group need 82 + 10 + 40 + 30 = 162. One would need 120, but a lone one leaves too.
        return [
            {tag: "two", room: 162, shown: [false, true, true, true], at: [0, 42, 92], more: 142},
            {tag: "none", room: 130, shown: [false, false, false, true], at: [30], more: 80}
        ];
    }
    function test_a_group_of_three_keeps_two_or_none(data) {
        const row = placed([control("hover", 40, "display"), control("legend", 40, "display"),
                            control("structureCurves", 40, "display"), control("reset", 40, "navigation")], 0, data.room);
        compare(row.shown, data.shown);
        compare(row.more, true);
        compare(places(row), data.at);
        compare(row.moreX, data.more);
    }
    function test_the_axis_buttons_move_as_one_data() {
        // The three take 64. Beside reset they need 64 + 10 + 40 = 114, and 144 with the More button.
        const axes = [control("a", 20, "along"), control("b", 20, "along"), control("c", 20, "along")];
        const kept = [control("a", 20, "along", {inMore: true}), axes[1], axes[2]];
        const wide = control("quantity", 200, "data"), reset = control("reset", 40, "navigation");
        return [
            {tag: "leave together", units: [...axes, reset], room: 110, shown: [false, false, false, true], at: [20], more: 70},
            {tag: "come back together", units: [...axes, wide, reset], room: 200, shown: [true, true, true, false, true], at: [28, 50, 72, 102], more: 152},
            {tag: "one kept in More", units: [...kept, wide, reset], room: 200, shown: [false, false, false, false, true], at: [65], more: 115}
        ];
    }
    function test_the_axis_buttons_move_as_one(data) {
        const row = placed(data.units, 0, data.room);
        compare(row.shown, data.shown);
        compare(row.more, true);
        compare(places(row), data.at);
        compare(row.moreX, data.more);
    }
}
