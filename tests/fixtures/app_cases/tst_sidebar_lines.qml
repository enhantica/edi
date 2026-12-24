// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The groups of a sidebar tab with one of them open (edi ADR-0017 §3): two or more folded groups above it are one line
// of icons, so are those below when the open group needs the room, a press on an icon opens its group, a press on the
// chevron or on the empty part of a line shows every title again, and a table takes the free height to the pixel.
Item {
    id: root

    width: EaStyle.Sizes.sideBarWidth
    height: 900

    readonly property real title: EaStyle.Sizes.tabBarHeight
    property var shownGroups: []
    property int tableRows: 30

    // Seven groups as Structure's Main tab has them: Atom sites holds the long table, Peak profile only fields.
    component Group: SideBarGroup {
        id: box

        required property var modelData
        property alias table: rows

        objectName: `group.${modelData.name}`
        title: modelData.title
        icon: "ed:cell"
        collapsed: true

        Column {
            spacing: 10
            DataTable {
                id: rows
                visible: box.modelData.rows !== undefined
                objectName: `${box.objectName}.table`
                width: EaStyle.Sizes.sideBarContentWidth
                columnWidths: [40, 100]
                sourceModel: box.modelData.rows === undefined ? 0 : box.modelData.rows < 0 ? root.tableRows : box.modelData.rows
                delegate: Item {
                    required property int index
                    width: ListView.view.width
                    implicitHeight: EaStyle.Sizes.tableRowHeight
                }
            }
            Item {
                width: 10
                height: box.modelData.fields ?? 40
            }
        }
    }

    EaComponents.SideBarColumn {
        id: column
        width: parent.width
        height: 700

        Repeater {
            id: groups
            model: root.shownGroups
            delegate: Group {}
        }
    }

    TestCase {
        name: "SidebarLines"
        when: windowShown

        readonly property var structure: [
            {
                "name": "structures",
                "title": "Structures (1)",
                "rows": 1
            },
            {
                "name": "space",
                "title": "Space group"
            },
            {
                "name": "cell",
                "title": "Cell"
            },
            {
                "name": "sites",
                "title": "Atom sites (30)",
                "rows": -1
            },
            {
                "name": "adp",
                "title": "Atomic displacement (30)",
                "rows": 30
            },
            {
                "name": "magnetic",
                "title": "Magnetic space group"
            },
            {
                "name": "moments",
                "title": "Magnetic moments (15)",
                "rows": 15
            }
        ]

        // The app folds its groups itself; the base's own folding is off, as the app sets it.
        function initTestCase() {
            EaGlobals.Vars.autoCollapseSideBarGroups = false;
        }
        function init() {
            Preferences.autoCollapse = true;
            Preferences.pinnedGroups = "";
            root.tableRows = 30;
            column.height = 700;
            show(structure);
        }
        function cleanupTestCase() {
            Preferences.pinnedGroups = "";
        }
        function show(list) {
            root.shownGroups = [];
            root.shownGroups = list;
            tryVerify(() => column.groups.length === list.length && column.groups.every((each, i) => each === groups.itemAt(i)), 3000);
            wait(20);
        }
        function group(name): var {
            for (let i = 0; i < groups.count; ++i)
                if (groups.itemAt(i).objectName === `group.${name}`)
                    return groups.itemAt(i);
            return null;
        }
        // A press where the title is, as a user, the assistant and the demo make it.
        function press(name) {
            mouseClick(group(name).titleArea);
            settle();
        }
        function settle() {
            tryVerify(() => !column.groups.some(each => each.folding), 3000);
            wait(20);
        }
        function names(line): string {
            return line.map(each => each.objectName.slice(6)).join(" ");
        }
        // Where an item stands in the column's window.
        function box(item): rect {
            return item.mapToItem(column, 0, 0, item.width, item.height);
        }

        function test_no_line_while_every_group_is_folded() {
            compare(column.above.length + column.below.length, 0);
            for (let i = 0; i < column.groups.length; ++i)
                compare(box(column.groups[i]).y, i * root.title);
        }

        function test_two_titles_above_become_a_line_and_one_stays() {
            press("space");
            compare(names(column.above), "", "one title above stays");
            compare(box(group("structures")).y, 0);
            compare(box(group("space")).y, root.title);

            press("cell");
            compare(names(column.above), "structures space");
            compare(box(group("cell")).y, root.title, "the open group is right under the line");
            compare(names(column.below), "", "the titles below fit, and stay");
            compare(box(group("sites")).y, box(group("cell")).y + group("cell").height);
        }

        // Each icon stands on one row, at a title's icon's place and a step apart.
        function test_the_line_is_the_icons_in_the_groups_order() {
            press("moments");
            compare(column.above.length, 6);
            const step = box(group("space")).x - box(group("structures")).x;
            compare(step, 36, "the icons are 36 px apart");
            for (const [i, each] of column.above.entries()) {
                const place = box(each);
                compare(place.y, 0);
                fuzzyCompare(place.x, box(column.above[0]).x + i * step, 0.01);
                compare(place.width, step);
                compare(place.height, root.title);
                verify(!each.pin.visible, "an icon has no pin");
            }
        }

        function test_an_icon_opens_its_group() {
            press("moments");
            press("cell");
            verify(!group("cell").collapsed);
            verify(group("moments").collapsed, "one group is open at a time");
            compare(names(column.above), "structures space");
        }

        function test_the_chevron_and_the_empty_line_fold() {
            const line = findChild(column, "sideBar.lineAbove");
            press("moments");
            mouseClick(findChild(line, "sideBar.lineAbove.fold"));
            settle();
            compare(column.groups.filter(each => !each.collapsed).length, 0);
            compare(column.above.length, 0);
            compare(box(group("moments")).y, 6 * root.title, "every title is back");

            press("moments");
            mouseClick(column, column.width - 60, root.title / 2);
            settle();
            verify(group("moments").collapsed);
            compare(column.above.length, 0);

            press("sites");
            compare(names(column.below), "adp magnetic moments");
            mouseClick(column, column.width - 60, column.height - root.title / 2);
            settle();
            verify(group("sites").collapsed);
        }

        function test_the_tooltip_is_the_title() {
            const level = EaGlobals.Vars.toolTipLevel;
            EaGlobals.Vars.toolTipLevel = "None";
            press("sites");
            for (const [name, text] of [["structures", "Structures (1)"], ["cell", "Cell"], ["adp", "Atomic displacement (30)"]]) {
                mouseMove(group(name).titleArea);
                tryVerify(() => group(name).iconToolTip.item !== null && group(name).iconToolTip.item.visible, 2000, `${name} shows its tooltip`);
                compare(group(name).iconToolTip.item.text, text);
                compare(group(name).titleArea.Accessible.name, text);
            }
            mouseMove(column, column.width / 2, column.height / 2);
            tryVerify(() => group("adp").iconToolTip.item === null, 2000);
            EaGlobals.Vars.toolTipLevel = level;
        }

        // The table ends where its group does, and the group at the line below: no row is left out and no strip is empty.
        function test_a_long_table_takes_the_free_height() {
            for (const height of [700, 761, 1103]) {
                column.height = height;
                press("sites");
                compare(names(column.below), "adp magnetic moments");
                const open = group("sites");
                compare(Math.round(box(open).y + open.height), height - root.title, `the group ends at the line in ${height} px`);
                verify(open.table.height < 30 * EaStyle.Sizes.tableRowHeight);
                verify(open.table.height > height - 5 * root.title - 80, "the table has the height");
                compare(column.contentHeight, height, "only the table scrolls");
                press("sites");
            }
        }

        function test_a_table_that_fits_shows_every_row() {
            root.tableRows = 6;
            press("sites");
            compare(group("sites").table.height, 6 * EaStyle.Sizes.tableRowHeight);
            compare(names(column.below), "", "the titles below stay under it");
            root.tableRows = 30;
            tryVerify(() => column.below.length === 3, 3000);
        }

        // One title below stays a title, at the bottom edge.
        function test_one_title_below_stays() {
            press("magnetic");
            press("adp");
            compare(names(column.below), "magnetic moments");
            show(structure.slice(0, 5));
            press("sites");
            compare(names(column.below), "");
            compare(Math.round(box(group("adp")).y), column.height - root.title);
            compare(box(group("adp")).x, 0);
        }

        function test_a_pinned_group_stays_whole() {
            Preferences.pinnedGroups = "group.structures";
            press("structures");
            press("sites");
            const pinned = group("structures"), open = group("sites");
            verify(!pinned.collapsed);
            compare(box(pinned).y, 0);
            compare(pinned.height, pinned.openHeight);
            compare(names(column.above), "space cell", "it is not counted");
            compare(box(group("space")).y, pinned.height, "the line follows it");
            compare(box(open).y, pinned.height + root.title);
            compare(Math.round(box(open).y + open.height), column.height - root.title);
        }

        // Two pinned tables keep five and a half rows, the open one gets what is left, at least one and a half.
        function test_pinned_tables_leave_the_open_one_a_part() {
            Preferences.pinnedGroups = "group.sites,group.adp";
            press("sites");
            press("adp");
            press("moments");
            const row = EaStyle.Sizes.tableRowHeight;
            compare(group("sites").table.height, 5.5 * row);
            compare(group("adp").table.height, 5.5 * row);
            compare(group("moments").table.height, 1.5 * row);
            verify(column.contentHeight > column.height, "then the column scrolls");
        }

        // Fields longer than the room scroll between the lines, under the group's own title.
        function test_long_fields_scroll_between_the_lines() {
            show(structure.map(each => each.name === "cell" ? Object.assign({
                    "fields": 1200
                }, each) : each));
            press("cell");
            compare(names(column.below), "sites adp magnetic moments");
            verify(column.contentHeight > column.height);
            const end = column.contentHeight - column.height;
            for (const at of [0, end / 2, end]) {
                column.contentY = at;
                compare(column.coveredAbove, at > 0 ? 2 * root.title : 0, "what they cover of the content");
                compare(column.coveredBelow, root.title);
                compare(box(group("space")).y, 0, "the line above stays");
                fuzzyCompare(box(group("cell").titleArea).y, root.title, 0.01, "the title stays under it");
                fuzzyCompare(box(group("sites")).y, column.height - root.title, 0.01, "and the line below at the edge");
            }
            fuzzyCompare(box(group("cell")).y + group("cell").height, column.height - root.title, 0.01, "the content ends above the line below");
            press("moments");
            compare(column.contentY, 0);
        }

        function test_one_or_two_groups_never_make_a_line() {
            show(structure.slice(2, 4));
            for (const name of ["cell", "sites"]) {
                press(name);
                compare(column.above.length + column.below.length, 0);
                compare(group(name).x, 0);
            }
            verify(group("cell").visible && group("cell").height === root.title);
        }

        // The keyboard: Enter opens the icon's group and folds on the chevron, Left and Right go along the icons.
        function test_the_keys_work_a_line() {
            press("moments");
            const fold = findChild(column, "sideBar.lineAbove.fold");
            fold.forceActiveFocus(Qt.TabFocusReason);
            keyClick(Qt.Key_Tab);
            verify(group("structures").titleArea.activeFocus, "the first icon follows the chevron");
            keyClick(Qt.Key_Right);
            keyClick(Qt.Key_Right);
            verify(group("cell").titleArea.activeFocus);
            keyClick(Qt.Key_Left);
            verify(group("space").titleArea.activeFocus);
            keyClick(Qt.Key_Right);
            keyClick(Qt.Key_Return);
            settle();
            verify(!group("cell").collapsed);
            fold.forceActiveFocus(Qt.TabFocusReason);
            keyClick(Qt.Key_Return);
            settle();
            verify(group("cell").collapsed);
            verify(group("cell").titleArea.activeFocus, "the folded group's title has the focus");
        }

        // More icons than fit at 36 px close up to 28 px; what still does not fit is counted in the last place.
        function test_many_icons_close_up_then_count_the_rest() {
            const many = count => Array.from({
                    "length": count
                }, (_, i) => ({
                            "name": `g${i}`,
                            "title": `Group ${i}`
                        }));
            const line = findChild(column, "sideBar.lineAbove");
            const fitting = step => Math.floor(line.iconRoom / step + 0.5);
            show(many(fitting(36) + 2));
            group(`g${fitting(36) + 1}`).collapsed = false;
            settle();
            compare(line.shown, line.count);
            verify(line.iconStep < 36 && line.iconStep >= 28);

            show(many(fitting(28) + 4));
            group(`g${fitting(28) + 3}`).collapsed = false;
            settle();
            compare(line.iconStep, 28);
            compare(line.shown, fitting(28) - 1);
            compare(findChild(line, "sideBar.lineAbove.more").text, "+4");
            compare(group("g0").opacity, 1);
            compare(group(`g${line.shown}`).opacity, 0);
            mouseClick(findChild(line, "sideBar.lineAbove.more"));
            settle();
            compare(column.above.length, 0, "it folds, as the chevron does");
        }

        // With "one group at a time" off, every group keeps its title.
        function test_no_lines_when_groups_open_side_by_side() {
            Preferences.autoCollapse = false;
            press("space");
            press("moments");
            verify(!group("space").collapsed && !group("moments").collapsed);
            compare(column.above.length + column.below.length, 0);
        }
    }
}
