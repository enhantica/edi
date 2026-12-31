// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import QtTest
import TooltipAcceptance 1.0

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app
import "../../unit/app/UiInteraction.js" as Ui

// The groups of a sidebar tab with one of them open (edi ADR-0017 §3): every title stays while all fits; where it does
// not, two or more folded groups below the open one are a line of icons, and where that is not enough, those above as
// well. A press on an icon opens its group, a press on the chevron or on the empty part of a line shows every title
// again, a table takes the free height to the pixel, and a press moves everything once, to where it stays.
Item {
    id: root

    width: EaStyle.Sizes.sideBarWidth
    height: 900

    readonly property real title: EaStyle.Sizes.tabBarHeight
    property var shownGroups: []
    property int tableRows: 30
    property bool narrowForOverflowPress: false
    Binding {
        target: EaStyle.Sizes
        property: "sideBarWidth"
        value: 360
        when: root.narrowForOverflowPress
    }

    // Seven groups as Structure's Main tab has them: Atom sites holds the long table, Peak profile only fields.
    component Group: SideBarGroup {
        id: box

        required property var modelData
        property alias table: rows

        objectName: `group.${modelData.name}`
        title: modelData.title
        icon: "ed:cell"
        collapsed: true
        // As a graphics card draws it: the layer puts a picture of the group beside it in the column, as tall as it.
        layer.enabled: true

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
                    width: EaStyle.Sizes.sideBarContentWidth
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
            failOnWarning(/TypeError|ReferenceError|Binding loop/);
            Preferences.autoCollapse = true;
            Preferences.pinnedGroups = "";
            root.tableRows = 30;
            column.height = 700;
            column.animated = false;
            show(structure);
        }
        function cleanupTestCase() {
            Preferences.pinnedGroups = "";
        }
        function show(list) {
            root.shownGroups = [];
            root.shownGroups = list;
            tryVerify(() => column.groups.length === list.length && column.groups.every((each, i) => each === groups.itemAt(i)), 3000);
            laidOut();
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
        function pressDrawnControl(item) {
            const point = Ui.pointerAfterFrame(this, root.Window.window, item);
            mouseClick(item, point.x, point.y);
        }
        function pressEmptyLine(line, y, x = column.width - 60) {
            // The blank part of the strip belongs to SideBarLine's MouseArea.
            const rest = line.children[0].children.find(item => item.acceptedButtons === Qt.LeftButton);
            verify(rest, "The empty strip has its folding input surface");
            const at = rest.mapFromItem(column, x, y);
            const point = Ui.pointerAfterFrame(this, root.Window.window, rest, at);
            mouseClick(rest, point.x, point.y);
        }
        function settle() {
            tryVerify(() => !column.groups.some(each => each.folding), 3000);
            laidOut();
        }
        // A title's row places its icon just before the next frame is drawn, which can take longer than the wait.
        function laidOut() {
            wait(20);
            verify(waitForPolish(root.Window.window), "the titles are laid out");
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

        // Where the open group fits with every title, there is no line, above or below.
        function test_every_title_stays_while_all_fits() {
            for (const name of ["space", "cell", "magnetic"]) {
                press(name);
                compare(names(column.above) + names(column.below), "", `${name} fits`);
                let top = 0;
                for (const each of column.groups) {
                    compare(box(each).y, top);
                    compare(box(each).x, 0);
                    top += each.height;
                }
                compare(column.contentHeight, top);
            }
        }

        // Titles go first below, then above, and only as far as the open group needs their room.
        function test_the_lines_come_below_first_then_above() {
            const row = EaStyle.Sizes.tableRowHeight;
            press("sites");
            // The open group with ten rows and the six other titles, to the pixel.
            root.tableRows = 10;
            tryVerify(() => group("sites").table.height === 10 * row, 3000);
            wait(20);
            const all = 6 * root.title + group("sites").height;
            for (const [height, above, below] of [[all, "", ""], [all - 1, "", "adp magnetic moments"], [all - 2 * root.title, "", "adp magnetic moments"], [all - 2 * root.title - 1, "structures space cell", "adp magnetic moments"], [all, "", ""]]) {
                column.height = height;
                wait(20);
                compare(names(column.above), above, `above in ${height} of ${all} px`);
                compare(names(column.below), below, `below in ${height} of ${all} px`);
                if (below !== "")
                    fuzzyCompare(box(column.below[0]).y, box(group("sites")).y + group("sites").height, 0.01, "the line is directly under the open group");
                compare(group("sites").table.height, 10 * row, "every row still shows");
            }
            column.height = all - 4 * root.title - 1;
            tryVerify(() => group("sites").table.height < 10 * row, 3000);
            compare(Math.round(box(group("sites")).y + group("sites").height), column.height - root.title);
        }

        // What is open and how high it is decides, not what was open before or when the rows came.
        function test_the_same_content_looks_the_same() {
            const look = () => JSON.stringify(column.groups.map(each => [box(each), each.table.height])) + names(column.above) + "|" + names(column.below);
            const seen = {};
            for (const from of ["structures", "sites", "cell", "moments"]) {
                for (const name of ["space", "sites", "adp", "moments"]) {
                    if (from === name)
                        continue;
                    press(from);
                    root.tableRows = 3;
                    press(name);
                    column.height = 300;
                    wait(20);
                    root.tableRows = 30;
                    column.height = 700;
                    wait(50);
                    seen[name] = seen[name] ?? look();
                    compare(look(), seen[name], `${name} after ${from}`);
                    column.arrange(false);
                    compare(look(), seen[name], "asked again, the answer is the same");
                }
            }
        }

        // Each icon stands on one row, at a title's icon's place, as far from the next as an icon from its title's text.
        function test_the_line_is_the_icons_in_the_groups_order() {
            const iconOf = each => each.titleArea.contentItem.children[1];
            const textOf = each => each.titleArea.contentItem.children[2];
            const gap = box(textOf(group("structures"))).x - box(iconOf(group("structures"))).x - iconOf(group("structures")).width;
            const first = box(iconOf(group("structures"))).x;
            press("moments");
            compare(column.above.length, 6);
            const step = box(group("space")).x - box(group("structures")).x;
            fuzzyCompare(box(iconOf(group("structures"))).x, first, 0.01, "the first icon stands where a title's does");
            for (const [i, each] of column.above.entries()) {
                const place = box(each);
                compare(place.y, 0);
                if (i > 0)
                    fuzzyCompare(box(iconOf(each)).x - box(iconOf(column.above[i - 1])).x - iconOf(each).width, gap, 0.01);
                fuzzyCompare(place.x, box(column.above[0]).x + i * step, 0.01);
                compare(place.width, step, "no space between two icons is without a press");
                compare(place.height, root.title);
                verify(!each.pin.visible, "an icon has no pin");
            }
        }

        function test_an_icon_opens_its_group() {
            press("moments");
            press("cell");
            verify(!group("cell").collapsed);
            verify(group("moments").collapsed, "one group is open at a time");
            compare(names(column.above), "", "all fits, and every title is back");
        }

        function test_the_chevron_and_the_empty_line_fold() {
            const line = findChild(column, "sideBar.lineAbove");
            press("moments");
            pressDrawnControl(findChild(line, "sideBar.lineAbove.fold"));
            settle();
            compare(column.groups.filter(each => !each.collapsed).length, 0);
            compare(column.above.length, 0);
            compare(box(group("moments")).y, 6 * root.title, "every title is back");

            press("moments");
            pressEmptyLine(line, root.title / 2);
            settle();
            verify(group("moments").collapsed);
            compare(column.above.length, 0);

            press("sites");
            compare(names(column.below), "adp magnetic moments");
            pressEmptyLine(findChild(column, "sideBar.lineBelow"), column.height - root.title / 2);
            settle();
            verify(group("sites").collapsed);
        }

        function test_first_drawn_icon_line_folds() {
            column.animated = Qt.binding(() => RenderingInfo.keepsLayers);
            const line = findChild(column, "sideBar.lineAbove");
            const fold = () => findChild(line, "sideBar.lineAbove.fold");
            verify(!fold()?.visible, "The chevron begins hidden");
            try {
                Ui.pressFirstDrawn(this, root.Window.window, fold,
                    () => mouseClick(group("moments").titleArea), "sidebar chevron");
                tryVerify(() => column.groups.every(each => each.collapsed), 2000,
                          "One first-frame click folds the open group without opening another");
                tryVerify(() => column.above.length === 0, 2000, "The first drawn click removes the icon line");
            } finally {
                // A failed press can leave a different group animating.
                if (column.underway) column.settle();
            }
        }

        function test_the_tooltip_is_the_title() {
            const originalLevel = Preferences.toolTipLevel;
            const originalDelay = Preferences.toolTipDelay;
            const delay = 1370;
            try {
                Preferences.toolTipDelay = delay;
                press("sites");
                for (const level of ["All", "Off"]) {
                    Preferences.toolTipLevel = level;
                    for (const [name, title] of [["structures", "Structures (1)"], ["cell", "Cell"], ["adp", "Atomic displacement (30)"]]) {
                        const target = group(name);
                        mouseMove(target.titleArea);
                        tryVerify(() => target.iconToolTip.item?.requested === true, 2000,
                                  name + " requests the icon title on hover");
                        const tip = target.iconToolTip.item;
                        compare(tip.delay, delay, name + " uses the delay selected in Preferences");
                        verify(!tip.visible, name + " starts with its tooltip closed");
                        if (level === "All") {
                            verify(TooltipClock.arm(tip), name + " starts the configured hover timer");
                            verify(TooltipClock.advance(delay - 1), name + " reaches the instant before the hover deadline");
                            verify(!tip.visible, name + " stays closed until the configured delay elapses");
                            verify(TooltipClock.advance(1), name + " reaches the hover deadline");
                            tryCompare(tip, "opened", true, 2000, name + " opens when the configured delay elapses");
                            compare(tip.text, title, name + " shows the title and its count");
                        } else {
                            verify(!TooltipClock.arm(tip), name + " starts no hover timer at None");
                            verify(!tip.opened, name + " keeps its hover text closed at None");
                        }
                        compare(target.titleArea.Accessible.name, title, name + " keeps its accessible title at either level");
                        mouseMove(column, column.width - 1, column.height / 2);
                        tryVerify(() => target.iconToolTip.item === null, 2000, name + " releases its tooltip when the pointer leaves");
                    }
                }
            } finally {
                Preferences.toolTipLevel = originalLevel;
                Preferences.toolTipDelay = originalDelay;
            }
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
            press("adp");
            compare(names(column.below), "magnetic moments");
            show(structure.slice(0, 5));
            press("sites");
            compare(names(column.below), "");
            compare(Math.round(box(group("adp")).y), column.height - root.title);
            compare(box(group("adp")).x, 0);
            verify(!group("sites").bottomBorder, "one line parts them, the title's own");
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

        // Two pinned tables keep five and a half rows, the open one gets what is left, at least two and a half.
        function test_pinned_tables_leave_the_open_one_a_part() {
            Preferences.pinnedGroups = "group.sites,group.adp";
            press("sites");
            press("adp");
            press("moments");
            const row = EaStyle.Sizes.tableRowHeight;
            compare(group("sites").table.height, 5.5 * row);
            compare(group("adp").table.height, 5.5 * row);
            compare(group("moments").table.height, 2.5 * row);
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
            press("moments");
            fold.forceActiveFocus(Qt.TabFocusReason);
            keyClick(Qt.Key_Return);
            settle();
            verify(group("moments").collapsed);
            verify(group("moments").titleArea.activeFocus, "the folded group's title has the focus");
        }

        // Where the icons are more than fit, the last place counts the rest.
        function test_many_icons_count_the_rest() {
            const many = count => Array.from({
                    "length": count
                }, (_, i) => ({
                            "name": `g${i}`,
                            "title": `Group ${i}`
                        }));
            const line = findChild(column, "sideBar.lineAbove");
            const fitting = Math.floor(line.iconRoom / line.iconStep + 0.5);
            show(many(fitting + 1));
            group(`g${fitting}`).collapsed = false;
            settle();
            compare(line.count, fitting);
            compare(line.shown, fitting);

            show(many(fitting + 4));
            group(`g${fitting + 3}`).collapsed = false;
            settle();
            compare(line.shown, fitting - 1);
            compare(findChild(line, "sideBar.lineAbove.more").text, "+4");
            compare(group("g0").opacity, 1);
            compare(group(`g${line.shown}`).opacity, 0);
            const more = findChild(line, "sideBar.lineAbove.more");
            const point = more.mapToItem(column, more.width / 2, more.height / 2);
            pressEmptyLine(line, point.y, point.x);
            settle();
            compare(column.above.length, 0, "it folds, as the chevron does");
        }

        function test_a_drawn_overflow_count_folds_during_the_slide() {
            const win = root.Window.window, view = win.contentItem, width = win.width;
            const authored = Array.from({length: 16}, (_, index) => ({
                name: `wide${index}`, title: `A very wide ordinary title for group ${index}`
            }));
            authored[15].rows = 30;
            root.narrowForOverflowPress = true;
            win.width = 360;
            tryCompare(win, "width", 360, 3000, "The window takes the overflowing sidebar width");
            show(authored);
            const more = findChild(column, "sideBar.lineAbove.more");
            verify(more, "The strip owns its overflow label");
            // A distinct test palette lets the visible count be identified in an ordinary composited frame.
            const ink = Qt.createQmlObject('import QtQuick; Binding { property: "color"; value: "#ff00ff" }', more);
            ink.target = more;
            column.animated = true;
            let queued = false, delivered = false, armed = true;
            const hit = () => more.mapToItem(view, more.width / 2, more.height / 2);
            const during = () => column.underway && column.share > .5 && more.visible && /^\+\d+$/.test(more.text);
            const sample = () => {
                if (!armed || queued || delivered || !during())
                    return;
                queued = true;
                Qt.callLater(() => {
                    queued = false;
                    if (!armed || !during())
                        return;
                    const frame = grabImage(view);
                    const point = hit();
                    if (!during())
                        return;
                    const covered = column.groups.slice(0, -1).some(each => {
                        const local = each.titleArea.mapFromItem(view, point.x, point.y);
                        return each.opacity > 0 && local.x >= 0 && local.x < each.titleArea.width &&
                            local.y >= 0 && local.y < each.titleArea.height;
                    });
                    if (!covered)
                        return;
                    const rect = more.mapToItem(view, 0, 0, more.width, more.height);
                    const sx = frame.width / view.width, sy = frame.height / view.height;
                    for (let x = Math.max(0, Math.ceil(rect.x * sx)); x < Math.min(frame.width, Math.floor((rect.x + rect.width) * sx)); ++x) {
                        for (let y = Math.max(0, Math.ceil(rect.y * sy)); y < Math.min(frame.height, Math.floor((rect.y + rect.height) * sy)); ++y) {
                            const colour = frame.pixel(x, y);
                            if (colour.r > .72 && colour.b > .72 && colour.g < .62) {
                                delivered = true;
                                console.log("Overflow count press", more.text, "at rendered point", point.x, point.y,
                                            "during slide", column.share);
                                mouseClick(view, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 0);
                                return;
                            }
                        }
                    }
                });
            };
            win.frameSwapped.connect(sample);
            try {
                mouseClick(group("wide15").titleArea);
                tryVerify(() => delivered, 3000, "A real press reaches painted +N ink while a title overlaps the moving slot");
                tryVerify(() => !column.underway, 3000, "The sidebar settles after the visible count is pressed");
                compare(names(column.groups.filter(each => !each.collapsed)), "",
                        "Pressing the drawn overflow count folds the strip and opens no other group");
            } finally {
                armed = false;
                win.frameSwapped.disconnect(sample);
                ink.when = false;
                ink.destroy();
                root.narrowForOverflowPress = false;
                win.width = width;
            }
        }

        // ── The movement ──────────────────────────────────────────────

        // Every title's place, height and text, every open table's height, the lines and the scroll.
        function state(): var {
            const now = {
                "scroll": column.contentY,
                "content": column.contentHeight,
                "line above": findChild(column, "sideBar.lineAbove").presence,
                "line below": findChild(column, "sideBar.lineBelow").presence
            };
            // How far a group's content reaches under the next title, and a title's text into the next one's.
            let covered = 0;
            for (const [i, each] of column.groups.slice(0, -1).entries()) {
                const next = column.groups[i + 1], apart = box(next).y - box(each).y;
                if (each.height > root.title + 0.01)
                    covered = Math.max(covered, each.height - apart);
                if (each.textOpacity > 0 && next.textOpacity > 0)
                    covered = Math.max(covered, EaStyle.Sizes.fontPixelSize - apart);
            }
            now["covered"] = Math.max(0, Math.round(covered * 100) / 100);
            for (const each of column.groups) {
                const icon = each.titleArea.contentItem.children[1], name = each.objectName.slice(6);
                now[`${name} x`] = box(icon).x;
                now[`${name} y`] = box(each.titleArea).y;
                now[`${name} height`] = each.height;
                now[`${name} text`] = each.textShown;
            }
            return now;
        }
        // The states drawn from a press to the end of the movement; nothing changes after it.
        function movement(name, meanwhile = null): var {
            const states = [state()], drawn = root.Window.window;
            const note = () => states.push(state());
            drawn.afterAnimating.connect(note);
            mouseClick(group(name).titleArea);
            verify(column.underway);
            meanwhile?.();
            tryVerify(() => !column.underway, 5000);
            states.push(state());
            drawn.afterAnimating.disconnect(note);
            let after = 0;
            const count = () => ++after;
            for (const each of column.groups) {
                each.heightChanged.connect(count);
                each.shownYChanged.connect(count);
                each.slideChanged.connect(count);
                each.textShownChanged.connect(count);
                each.table.heightChanged.connect(count);
            }
            column.contentYChanged.connect(count);
            column.contentHeightChanged.connect(count);
            wait(300);
            compare(after, 0, `nothing moves after ${name} has opened`);
            for (const each of column.groups) {
                each.heightChanged.disconnect(count);
                each.shownYChanged.disconnect(count);
                each.slideChanged.disconnect(count);
                each.textShownChanged.disconnect(count);
                each.table.heightChanged.disconnect(count);
            }
            column.contentYChanged.disconnect(count);
            column.contentHeightChanged.disconnect(count);
            return states;
        }
        // Each goes one way, straight from its first place to its last, all of them the same share of the way at a time.
        function checkOneWay(states, what) {
            verify(states.length > 5, `${what} is seen moving`);
            const first = states[0], last = states[states.length - 1];
            for (const each of states)
                compare(each["covered"], 0, `${what}: nothing covers its neighbour`);
            for (const key of Object.keys(last)) {
                const way = last[key] - first[key];
                // The next title gives a group that opens from a line its room as it goes.
                const spare = key.endsWith("height") ? root.title * 0.36 : 0.01;
                for (let i = 1; i < states.length; ++i) {
                    const step = states[i][key] - states[i - 1][key];
                    verify(Math.abs(step) < 0.01 || step * way > 0, `${what}: ${key} turns, ${states[i - 1][key]} to ${states[i][key]} on the way from ${first[key]} to ${last[key]}`);
                    verify(Math.abs(step) <= Math.abs(way) * 0.36 + spare, `${what}: ${key} jumps from ${states[i - 1][key]} to ${states[i][key]}`);
                }
            }
        }

        function test_a_press_moves_everything_once() {
            column.animated = true;
            press("structures");
            for (const name of ["sites", "space", "moments", "cell", "adp", "structures", "moments", "sites"])
                checkOneWay(movement(name), name);
        }

        // The titles lie over the line's chevron until they have gone into it: a press there is the chevron's.
        function test_the_chevron_takes_its_press_while_the_line_comes() {
            const line = findChild(column, "sideBar.lineAbove"), fold = findChild(line, "sideBar.lineAbove.fold");
            for (const frames of [1, 3, 6]) {
                column.animated = false;
                show(structure);
                column.animated = true;
                let drawn = 0;
                const count = () => drawn += line.visible ? 1 : 0;
                root.Window.window.frameSwapped.connect(count);
                mouseClick(group("moments").titleArea);
                tryVerify(() => drawn >= frames, 3000, "", 1);
                root.Window.window.frameSwapped.disconnect(count);
                verify(column.underway, `the line is on its way after ${drawn} frames`);
                mouseClick(fold);
                verify(group("moments").collapsed, `the chevron folds the open group after ${drawn} frames`);
                verify(group("structures").collapsed, "and opens none");
                settle();
                compare(column.groups.filter(each => !each.collapsed).length, 0);
            }
        }

        // Before the line shows there is no chevron to press: the title still takes its press.
        function test_the_title_keeps_its_press_until_the_line_shows() {
            const line = findChild(column, "sideBar.lineAbove"), fold = findChild(line, "sideBar.lineAbove.fold");
            column.animated = true;
            mouseClick(group("moments").titleArea);
            verify(column.underway && column.share === 0 && !fold.visible);
            mouseClick(column, fold.x + fold.width / 2, root.title / 2);
            verify(!group("structures").collapsed, "the title opens its group");
            settle();
            compare(names(column.groups.filter(each => !each.collapsed)), "structures");
        }

        // A long group scrolled under its held title folds into a line above or below: nothing of it stays over the chevron.
        function test_a_scrolled_group_leaves_the_chevron_free_data() {
            return [
                {
                    "tag": "line above",
                    "next": "moments",
                    "fields": 1200,
                    "line": "sideBar.lineAbove"
                },
                {
                    "tag": "line below",
                    "next": "structures",
                    "fields": 450,
                    "line": "sideBar.lineBelow"
                }
            ];
        }
        function test_a_scrolled_group_leaves_the_chevron_free(data) {
            const line = findChild(column, data.line), fold = findChild(line, `${data.line}.fold`), held = () => group("sites");
            const long = structure.map(each => Object.assign({}, each, each.name === "sites" ? {
                    "fields": 1200
                } : each.name === data.next ? {
                    "fields": data.fields
                } : {}));
            for (const frames of [2, 4, 7]) {
                column.animated = false;
                show(long);
                press("sites");
                column.contentY = (column.contentHeight - column.height) / 2;
                wait(20);
                verify(held().titleOffset > 0 && held().titleShade.visible, "the title is held");
                column.animated = true;
                let drawn = 0, covered = 0;
                const count = () => {
                    drawn += column.share > 0 ? 1 : 0;
                    covered += held().titleShade.visible ? 1 : 0;
                };
                root.Window.window.frameSwapped.connect(count);
                mouseClick(group(data.next).titleArea);
                tryVerify(() => drawn >= frames, 3000, "", 1);
                root.Window.window.frameSwapped.disconnect(count);
                verify(column.underway, `on its way after ${drawn} frames`);
                compare(covered, 0, "the shade under the held title is gone");
                mouseClick(fold);
                verify(group(data.next).collapsed, `the chevron folds the open group after ${drawn} frames`);
                settle();
                compare(names(column.groups.filter(each => !each.collapsed)), "");
            }
        }

        // A table has the height it keeps from the first step of its group's opening.
        function test_a_table_opens_at_its_height() {
            column.animated = true;
            press("structures");
            const heights = [];
            const note = () => heights.push(group("sites").table.height);
            column.shareChanged.connect(note);
            press("sites");
            column.shareChanged.disconnect(note);
            verify(heights.length > 5);
            for (const height of heights)
                compare(height, group("sites").table.height);
        }

        // Another press on the way goes on from there, and the end is the same as without the first.
        function test_a_press_on_the_way_goes_on_from_there() {
            press("moments");
            const wanted = JSON.stringify(state());
            press("structures");
            column.animated = true;
            const states = movement("sites", () => {
                tryVerify(() => column.share > 0.3 && column.share < 0.95, 3000);
                const before = state();
                mouseClick(group("moments").titleArea);
                const now = state();
                for (const key of Object.keys(now))
                    fuzzyCompare(now[key], before[key], 0.01, `${key} stays where it was at the press`);
            });
            compare(JSON.stringify(states[states.length - 1]), wanted);
        }

        // Rows that come on the way, or after it, change where it ends and not that it goes there without a jump.
        function test_rows_that_come_late() {
            root.tableRows = 1;
            press("structures");
            column.animated = true;
            const states = movement("sites", () => {
                tryVerify(() => column.share > 0.3, 3000);
                root.tableRows = 30;
            });
            for (let i = 1; i < states.length; ++i)
                verify(states[i]["sites height"] >= states[i - 1]["sites height"] - 0.01, "the group only grows");
            compare(names(column.below), "adp magnetic moments");
            compare(Math.round(box(group("sites")).y + group("sites").height), column.height - root.title);
            // At rest what comes is shown at once.
            root.tableRows = 2;
            tryVerify(() => column.below.length === 0, 3000);
            verify(!column.underway);
        }

        // Without a graphics card a press shows the end at once.
        function test_no_movement_with_the_software_painter() {
            press("structures");
            mouseClick(group("sites").titleArea);
            verify(!column.underway && !group("sites").folding);
            compare(Math.round(box(group("sites")).y + group("sites").height), column.height - root.title);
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
