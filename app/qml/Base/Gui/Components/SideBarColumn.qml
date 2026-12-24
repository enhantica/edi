// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; no layer with the software painter (ADR-0015). It also gives its groups their places:
// the folded groups above and below the open one as one line each, and the tables the free height (ADR-0017 §3).
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

Flickable {
    id: sideBarColumn

    default property alias content: column.data
    readonly property int childrenCount: column.children.length

    // The groups the tab shows, in their order, and the open one that the lines are about.
    property var groups: []
    property Item openGroup: null
    // Its name: another block's groups are made anew, and the same one is the open group again.
    property string openName: ""
    // The folded groups each line stands for; empty where the titles stay.
    property var above: []
    property var below: []
    // The one title below that is kept at the bottom edge when the open group needs the room.
    property Item lastTitle: null

    readonly property real titleHeight: EaStyle.Sizes.tabBarHeight
    readonly property real scrolled: Math.max(0, Math.min(contentY, contentHeight - height))
    // What the lines and the open group's title cover of the content while it scrolls, at the top and at the bottom.
    readonly property bool scrolls: contentHeight > height + 1
    readonly property real openHead: openGroup === null ? 0 : titleHeight * (above.length > 0 ? 2 : 1)
    readonly property real openTop: openGroup === null ? 0 : openGroup.y + shiftY(openGroup) + titleHeight - openHead
    readonly property real coveredAbove: scrolls && scrolled > openTop ? openHead : 0
    readonly property real coveredBelow: scrolls && (below.length > 0 || lastTitle !== null) ? titleHeight : 0

    //enabled: childrenCount

    // A line takes one title's height for all its groups.
    contentHeight: column.height - titleHeight * (Math.max(0, above.length - 1) + Math.max(0, below.length - 1))
    contentWidth: column.width

    // Drawn through a layer: in the web build on Windows a clipped item crossing the edge of an enclosing
    // clip loses its own clip, and inside a layer it does not. The clip stays for input and visibility.
    clip: true
    layer.enabled: RenderingInfo.keepsLayers
    flickableDirection: Flickable.VerticalFlick

    ScrollBar.vertical: EaElements.ScrollBar {
        policy: ScrollBar.AsNeeded
        interactive: false
        topPadding: sideBarColumn.scrolls ? sideBarColumn.openHead : 0
        bottomPadding: sideBarColumn.coveredBelow
    }

    onHeightChanged: arrangeLater()
    onVisibleChanged: arrange()
    Connections {
        target: Preferences
        function onAutoCollapseChanged() {
            sideBarColumn.arrangeLater();
        }
    }

    // ── Where a group stands ────────────────────────────────────────────

    // The line a group is in, or null.
    function lineOf(group: var): var {
        return above.includes(group) ? lineAbove : below.includes(group) ? lineBelow : null;
    }
    // How far a group stands from where the column puts it: a group in a line on its icon's place, any other moved up by
    // the titles the lines took away.
    function shiftX(group: var): real {
        const line = lineOf(group);
        return line === null ? 0 : line.iconX((line === lineAbove ? above : below).indexOf(group));
    }
    function shiftY(group: var): real {
        const line = lineOf(group);
        if (line !== null)
            return line.place - group.y;
        const at = groups.indexOf(group), open = groups.indexOf(openGroup);
        if (at < 0 || open < 0)
            return 0;
        const before = hidden => hidden.filter(other => groups.indexOf(other) < at).length;
        const shift = -titleHeight * (at < open ? before(above) : Math.max(0, above.length - 1) + before(below));
        return group === lastTitle ? Math.min(shift, scrolled + height - titleHeight - group.y) : shift;
    }
    // The open group's title stays under the line above while its content scrolls.
    function titleOffset(group: var): real {
        if (group !== openGroup)
            return 0;
        const top = group.y + shiftY(group);
        return Math.max(0, Math.min(scrolled + (above.length > 0 ? titleHeight : 0) - top, group.height - titleHeight));
    }

    // ── Folding ─────────────────────────────────────────────────────────

    // Every open group folded, except those pinned beside the open one.
    function foldAll() {
        const open = openGroup;
        for (const group of groups)
            if (group.collapsible && !group.collapsed && (group === open || !group.pinned))
                group.collapsed = true;
        return open;
    }
    // The next icon of a line, or the one before.
    function focusIcon(group: var, step: int) {
        const line = above.includes(group) ? above : below;
        const next = line[line.indexOf(group) + step];
        if (next !== undefined && next.enabled)
            next.titleArea.forceActiveFocus(Qt.TabFocusReason);
    }
    function groupToggled(group: var) {
        if (!group.collapsed) {
            openGroup = group;
            openName = group.objectName;
        }
        arrange();
    }

    // ── The lines and the tables' room ──────────────────────────────────

    function arrangeLater() {
        Qt.callLater(arrange);
    }
    // Not while the page is hidden: which groups it shows is not known then.
    function arrange() {
        if (!visible)
            return;
        column.forceLayout();
        const same = (one, other) => one.length === other.length && one.every((group, i) => group === other[i]);
        const listed = SideBarGroups.orderedChildren(column).filter(child => child.collapsible !== undefined && child.visible && child.listed !== false);
        if (!same(groups, listed))
            groups = listed;
        const isOpen = group => group.collapsible && !group.collapsed;
        const before = openGroup;
        if (!Preferences.autoCollapse)
            openGroup = null;
        else if (openGroup === null || !groups.includes(openGroup) || !isOpen(openGroup))
            openGroup = groups.find(group => isOpen(group) && (!group.pinned || group.objectName === openName)) ?? null;
        const shown = plan(openGroup);
        if (!same(above, shown.above))
            above = shown.above;
        if (!same(below, shown.below))
            below = shown.below;
        lastTitle = shown.lastTitle;
        for (const [table, rows] of shown.rows)
            table.takeRows(rows);
        // A folded group's tables have the rows they show once it opens, so its opening changes none.
        for (const group of groups) {
            if (!group.collapsible || !group.collapsed)
                continue;
            const held = tablesIn(group);
            if (held.length === 0)
                continue;
            const then = plan(group);
            for (const table of held)
                table.takeRows(then.rows.get(table) ?? table.rowsFor(height));
        }
        column.forceLayout();
        if (openGroup !== null && openGroup !== before)
            reveal(true);
    }
    function tablesIn(item: var): var {
        const found = [];
        for (const child of item.children)
            if (child.takeRows !== undefined)
                found.push(child);
            else
                found.push(...tablesIn(child));
        return found;
    }
    // The column with `target` open: the groups in each line, and the rows of every table it shows. Whatever the tables
    // show now, it comes out the same.
    function plan(target: var): var {
        const folding = Preferences.autoCollapse, title = titleHeight;
        const single = folding && target !== null;
        const isOpen = group => group === target || !group.collapsible || (!group.collapsed && (target === openGroup || group.pinned || !folding));
        const at = groups.indexOf(target);
        const foldedAbove = single ? groups.filter((group, i) => i < at && !isOpen(group)) : [];
        const foldedBelow = single ? groups.filter((group, i) => i > at && !isOpen(group)) : [];
        const above = foldedAbove.length > 1 ? foldedAbove : [];
        // Everything but the rows of the tables shown. A group kept open beside the target keeps its tables short.
        let fixed = -title * Math.max(0, above.length - 1);
        const rows = new Map(), filling = [];
        const beside = single && groups.some(group => group !== target && group.collapsible && isOpen(group));
        for (const child of column.children) {
            if (!child.visible || child === lineAbove || child === lineBelow)
                continue;
            const isGroup = groups.includes(child);
            if (isGroup && !isOpen(child)) {
                fixed += title;
                continue;
            }
            const tables = tablesIn(child).filter(table => table.visible);
            for (const table of tables)
                table.layOut();
            fixed += isGroup ? child.openHeight : child.height;
            for (const table of tables) {
                fixed -= table.height - table._headerHeight;
                if (single && isGroup && child !== target && child.collapsible) {
                    rows.set(table, Math.min(Math.max(1, table.count), EaStyle.Sizes.tableMaxRowCountShow + 0.5));
                    fixed += table.rowsHeight(rows.get(table));
                } else {
                    filling.push(table);
                }
            }
        }
        const needed = new Map(filling.map(table => [table, table.rowsHeight(Math.max(1, table.count))]));
        const fits = fixed + [...needed.values()].reduce((sum, need) => sum + need, 0) <= height + 0.5;
        const below = !fits && foldedBelow.length > 1 ? foldedBelow : [];
        fixed -= title * Math.max(0, below.length - 1);
        share(filling, needed, Math.floor(height - fixed), beside ? 1.5 : 2.5, rows);
        // One title below stays in view, unless a pinned open group follows it.
        const last = groups[groups.length - 1];
        return {
            above,
            below,
            rows,
            "lastTitle": !fits && foldedBelow.length === 1 && foldedBelow[0] === last ? last : null
        };
    }
    // The tables share the room: one that needs less than an equal share shows all its rows and leaves the rest to the
    // others, and none shows fewer than `least` rows.
    function share(tables: var, needed: var, room: real, least: real, rows: var) {
        let waiting = tables.slice();
        while (waiting.length > 0) {
            const each = room / waiting.length;
            const settled = waiting.filter(table => needed.get(table) <= each || table.rowsHeight(least) >= each);
            for (const table of settled) {
                const taken = Math.min(needed.get(table), Math.max(each, table.rowsHeight(least)));
                rows.set(table, table.rowsFor(taken));
                room -= taken;
            }
            if (settled.length === 0) {
                for (const table of waiting)
                    rows.set(table, table.rowsFor(each));
                return;
            }
            waiting = waiting.filter(table => !settled.includes(table));
        }
    }
    // The open group's title in view and, where it has just opened, its content from the start.
    function reveal(fromStart: bool) {
        if (openGroup === null)
            return;
        if ((fromStart && contentY > openTop) || openTop + 3 * titleHeight > contentY + height)
            contentY = Math.max(0, Math.min(openTop, contentHeight - height));
    }

    Column {
        id: column

        width: EaStyle.Sizes.sideBarWidth

        // Not at every frame of a fold: it changes no group's place and no table's room.
        onHeightChanged: if (!sideBarColumn.groups.some(group => group?.folding))
            sideBarColumn.arrangeLater()
        onChildrenChanged: sideBarColumn.arrangeLater()
        // After the groups it stands for, for the Tab key's order.
        Component.onCompleted: {
            lineBelow.parent = null;
            lineBelow.parent = column;
        }

        SideBarLine {
            id: lineAbove
            objectName: "sideBar.lineAbove"
            column: sideBarColumn
            count: sideBarColumn.above.length
            place: sideBarColumn.openGroup ? Math.max(sideBarColumn.openGroup.y - count * sideBarColumn.titleHeight, sideBarColumn.scrolled) : 0
        }
        SideBarLine {
            id: lineBelow
            objectName: "sideBar.lineBelow"
            column: sideBarColumn
            count: sideBarColumn.below.length
            atBottom: true
            place: sideBarColumn.scrolled + sideBarColumn.height - sideBarColumn.titleHeight
        }
    }
}
