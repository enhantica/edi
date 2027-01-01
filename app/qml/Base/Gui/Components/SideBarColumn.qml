// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; no layer with the software painter (ADR-0015). It also gives its groups their places:
// where they do not all fit, the folded ones below and above the open one as a line each, and the tables the free height
// (ADR-0017 §3).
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
    // The open group's top in the content, with every movement over.
    property real openPlace: 0
    readonly property real openHead: openGroup === null ? 0 : titleHeight * (above.length > 0 ? 2 : 1)
    readonly property real openTop: openGroup === null ? 0 : openPlace + titleHeight - openHead
    readonly property real coveredAbove: scrolls && scrolled > openTop ? openHead : 0
    readonly property real coveredBelow: scrolls && (below.length > 0 || lastTitle !== null) ? titleHeight : 0

    // ── One movement ────────────────────────────────────────────────────

    // A click works out where every title, icon and height will stay (`arrange`), and from there everything goes from
    // where it is to that place by this one share, 0 to 1, along the base's curve. At 1 nothing is left to move. The
    // software painter shows the end at once.
    property bool animated: RenderingInfo.keepsLayers
    property bool underway: false
    property real share: 1
    // Each step waits until the last one is drawn, and is at most 40 ms long: a frame that takes long, such as the one
    // that makes a table's rows, delays the movement and does not skip it. In a window that draws nothing it ends at once.
    property real passed: 0
    property real waited: 0
    property bool drawn: false
    property int undrawn: 0
    readonly property FrameAnimation clock: FrameAnimation {
        running: sideBarColumn.underway
        onTriggered: sideBarColumn.step(frameTime)
    }
    function begin() {
        underway = true;
        passed = 0;
        waited = 0;
        drawn = false;
        undrawn = 0;
        startScroll = contentY;
    }
    function step(frameTime: real) {
        waited += frameTime;
        if (!drawn) {
            if (passed === 0)
                waited = 0;
            if (++undrawn > 30)
                settle();
            return;
        }
        // What the group made to open has its height by now.
        if (passed === 0)
            arrange(false);
        passed = Math.min(1, passed + Math.min(waited, 0.04) * 1000 / AppSizes.sideBarFoldMs);
        waited = 0;
        drawn = false;
        undrawn = 0;
        share = eased(passed);
        if (passed === 1)
            settle();
    }
    Connections {
        target: sideBarColumn.underway ? sideBarColumn.Window.window : null
        function onAfterAnimating() {
            sideBarColumn.drawn = true;
        }
    }
    // The base's curve (Easing.OutQuint).
    function eased(passed: real): real {
        return 1 - Math.pow(1 - passed, 5);
    }
    function between(from: real, to: real): real {
        return share === 1 ? to : from + (to - from) * share;
    }
    // The group just opened, whose title comes into view.
    property Item opened: null
    // Several groups fold and open in one click; the places are worked out after the last.
    property int holds: 0
    // A height changed while the movement itself was changing heights.
    property bool asked: false
    // Where the movement began: the content's height, its scroll, and the tables of groups that stay open. The groups keep
    // their own (SideBarGroup.startY and the others).
    property real startContentHeight: 0
    property real placeContentHeight: 0
    property real startScroll: 0
    property var scrollEnds: null
    property var tableEnds: []
    // How far the content is scrolled once the movement is over.
    readonly property real restScrolled: Math.max(0, Math.min(scrollEnds !== null ? scrollEnds[1] : contentY, placeContentHeight - height))
    onShareChanged: {
        for (const [table, from, to] of tableEnds)
            table.takeHeight(between(from, to));
        if (scrollEnds !== null)
            contentY = between(scrollEnds[0], scrollEnds[1]);
    }
    onMovementStarted: scrollEnds = null
    function settle() {
        share = 1;
        underway = false;
        scrollEnds = null;
        tableEnds = [];
        opened = null;
        for (const group of groups)
            group.folding = false;
        placeFolded();
        if (asked)
            arrangeLater();
        asked = false;
    }

    contentHeight: groups.length === 0 ? column.height : between(startContentHeight, placeContentHeight)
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

    // At once, so a window that is made larger or smaller draws no frame with the tables still at their old height.
    onHeightChanged: groups.length > 0 ? arrange(false) : arrangeLater()
    onVisibleChanged: visible ? arrange(false) : settle()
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
    // Where a group stays with every movement over: at its place, or at the edge its line or the last title keeps to where
    // the content goes on behind it.
    function restY(group: var): real {
        const bottom = restScrolled + height - titleHeight;
        return above.includes(group) ? Math.max(group.placeY, restScrolled) : below.includes(group) || group === lastTitle ? Math.min(group.placeY, bottom) : group.placeY;
    }
    // How far a group's title is moved down over its content: the open one's stays under the line above.
    function restOffset(group: var): real {
        const top = restScrolled + (above.length > 0 ? titleHeight : 0);
        return group === openGroup ? Math.max(0, Math.min(top - restY(group), group.placeHeight - titleHeight)) : 0;
    }

    // ── Folding ─────────────────────────────────────────────────────────

    // The group whose icon is drawn at a point of the sidebar, while the icons stand in a line or move there; or null.
    function iconAt(point: point): var {
        let found = null, nearest = lineAbove.iconStep / 2;
        for (const group of groups) {
            const icon = group.titleIcon;
            if (group.textShown === 1 || !group.iconFits || !icon.visible)
                continue;
            const middle = icon.mapToItem(sideBarColumn, icon.width / 2, icon.height / 2);
            const away = Math.abs(point.x - middle.x);
            if (away <= nearest && Math.abs(point.y - middle.y) <= titleHeight / 2) {
                found = group;
                nearest = away;
            }
        }
        return found;
    }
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
    function groupToggled(group: var, moved: bool) {
        if (!group.collapsed) {
            openGroup = group;
            openName = group.objectName;
            opened = group;
        }
        if (holds === 0)
            arrange(moved);
    }

    // The column is being removed: its functions can no longer be called, which its groups, removed after it, ask first.
    property bool removed: false
    Component.onDestruction: removed = true

    // ── The lines and the tables' room ──────────────────────────────────

    // Asked again whenever something the places depend on changes: the column's height, the groups it shows, or a height
    // in them (SideBarGroup.openHeight, DataTable.fullHeight). The answer depends on nothing else, so no order of loading changes it.
    function arrangeLater() {
        Qt.callLater(arrange, false);
    }
    function heightsChanged() {
        if (underway && tableEnds.length > 0)
            asked = true;
        else
            arrangeLater();
    }
    // Not while the page is hidden: which groups it shows is not known then.
    function arrange(moved: bool) {
        if (!visible)
            return;
        const listed = shownChildren().filter(child => child.sideBarColumn === sideBarColumn && child.listed !== false);
        const known = groups.filter(group => Qt.isQtObject(group));
        const starts = new Map(known.map(group => [group, group.shownPlace()]));
        const from = {
            "contentHeight": contentHeight,
            "contentY": contentY,
            "above": lineAbove.presence,
            "below": lineBelow.presence
        };
        const same = (one, other) => one.length === other.length && one.every((group, i) => group === other[i]);
        if (!same(groups, listed))
            groups = listed;
        const isOpen = group => group.collapsible && !group.collapsed;
        if (!Preferences.autoCollapse)
            openGroup = null;
        else if (openGroup === null || !groups.includes(openGroup) || !isOpen(openGroup))
            openGroup = groups.find(group => isOpen(group) && (!group.pinned || group.objectName === openName)) ?? null;

        const shown = plan(openGroup);
        if (moved && animated)
            begin();
        const reached = underway ? eased(passed) : 1;
        // What the movement has to start from to be, at the share reached, where it is now.
        const start = (now, to) => reached === 1 ? to : (now - reached * to) / (1 - reached);

        if (!same(above, shown.above))
            above = shown.above;
        if (!same(below, shown.below))
            below = shown.below;
        lastTitle = shown.lastTitle;
        placeContentHeight = shown.contentHeight;
        startContentHeight = start(from.contentHeight, shown.contentHeight);
        lineAbove.startPresence = start(from.above, above.length > 0 ? 1 : 0);
        lineBelow.startPresence = start(from.below, below.length > 0 ? 1 : 0);
        share = reached;
        const ends = [];
        for (const [table, tableHeight] of shown.tables) {
            const group = groups.find(each => each.tables.includes(table));
            // A group that was folded opens over its table as it will stay.
            if (underway && group !== undefined && (starts.get(group)?.height ?? 0) > titleHeight + 0.5 && !group.opening)
                ends.push([table, start(table.height, tableHeight), tableHeight]);
            else
                table.takeHeight(tableHeight);
        }
        tableEnds = ends;
        for (const group of groups) {
            group.placeY = shown.tops.get(group);
            group.placeHeight = shown.heights.get(group);
            group.placeUnfolded = group.collapsed ? 0 : 1;
            group.placed = true;
        }
        for (const group of known)
            if (!groups.includes(group))
                group.folding = group.placed = false;
        openPlace = openGroup === null ? 0 : shown.tops.get(openGroup);
        // The open group's title in view and, where it has just opened, its content from the start.
        const most = Math.max(0, placeContentHeight - height);
        const now = underway ? startScroll : contentY;
        const hidden = openGroup !== null && openGroup === opened && (now > openTop || openTop + 3 * titleHeight > now + height);
        const to = Math.min(hidden ? openTop : now, most);
        if (underway)
            scrollEnds = Math.abs(to - contentY) > 0.01 || scrollEnds !== null ? [start(from.contentY, to), to] : null;
        else if (hidden || contentY > most)
            contentY = Math.max(0, to);
        for (const group of groups)
            group.startFrom(starts.get(group), start);
        if (!underway) {
            opened = null;
            placeFolded();
        }
    }
    // A folded group's tables have the rows they show once it opens, so its opening changes none.
    function placeFolded() {
        for (const group of groups) {
            if (!group.collapsible || !group.collapsed || !group.tables.some(table => table.visible))
                continue;
            for (const [table, tableHeight] of plan(group).tables)
                if (group.tables.includes(table))
                    table.takeHeight(tableHeight);
        }
    }
    // The column's children in their order that take room in it. Not the picture of a group drawn through a layer
    // (layer.enabled): it is the group's sibling, as tall as the group, and is there on a graphics card only.
    function shownChildren(): var {
        return SideBarGroups.orderedChildren(column).filter(child => child.visible && child !== lineAbove && child !== lineBelow && !(child instanceof ShaderEffectSource));
    }
    // The column with `target` open: the groups in each line, every group's top and height, and the height of every table
    // it shows. From the heights alone, so the same content always looks the same, whatever was open before:
    // every title stays where the open group fits with them, its tables with all their rows. Where it does not, the
    // folded groups below become a line; where that is not enough, those above as well.
    function plan(target: var): var {
        const folding = Preferences.autoCollapse, title = titleHeight;
        const single = folding && target !== null;
        const isOpen = group => group === target || !group.collapsible || (!group.collapsed && (target === openGroup || group.pinned || !folding));
        const at = groups.indexOf(target);
        const foldedAbove = single ? groups.filter((group, i) => i < at && !isOpen(group)) : [];
        const foldedBelow = single ? groups.filter((group, i) => i > at && !isOpen(group)) : [];
        const children = shownChildren();
        // Everything but the tables that share the room. A group kept open beside the target keeps its tables short.
        let fixed = 0;
        const tables = new Map(), sharing = [];
        for (const child of children) {
            if (!groups.includes(child)) {
                fixed += child.height;
                continue;
            }
            if (!isOpen(child)) {
                fixed += title;
                continue;
            }
            fixed += child.bareHeight();
            for (const table of child.tables) {
                if (!table.visible)
                    continue;
                if (single && child !== target && child.collapsible) {
                    tables.set(table, Math.min(table.fullHeight, table.heightFor(EaStyle.Sizes.tableMaxRowCountShow + 0.5)));
                    fixed += tables.get(table);
                } else {
                    sharing.push(table);
                }
            }
        }
        const missing = sharing.reduce((sum, table) => sum + table.fullHeight, 0) + fixed - height;
        const fits = missing <= 0.5;
        const below = !fits && foldedBelow.length > 1 ? foldedBelow : [];
        const saved = title * Math.max(0, below.length - 1);
        const above = missing - saved > 0.5 && foldedAbove.length > 1 ? foldedAbove : [];
        fixed -= saved + title * Math.max(0, above.length - 1);
        shareRoom(sharing, height - fixed, tables);

        const tops = new Map(), heights = new Map();
        let top = 0;
        for (const child of children) {
            const inLine = above.includes(child) || below.includes(child);
            if (child === target && above.length > 0) {
                for (const group of above)
                    tops.set(group, top);
                top += title;
            }
            if (!inLine)
                tops.set(child, top);
            let tall = groups.includes(child) ? title : child.height;
            if (groups.includes(child) && isOpen(child))
                tall = child.bareHeight() + child.tables.reduce((sum, table) => sum + (tables.get(table) ?? 0), 0);
            heights.set(child, tall);
            if (!inLine)
                top += tall;
        }
        for (const group of below)
            tops.set(group, top);
        // One title below stays in view, unless a pinned open group follows it.
        const last = groups[groups.length - 1];
        return {
            above,
            below,
            tables,
            tops,
            heights,
            "contentHeight": top + (below.length > 0 ? title : 0),
            "lastTitle": !fits && foldedBelow.length === 1 && foldedBelow[0] === last ? last : null
        };
    }
    // The tables share the room: one that needs less than an equal share shows all its rows and leaves the rest to the
    // others, and none shows fewer than two and a half rows.
    function shareRoom(sharing: var, room: real, heights: var) {
        let waiting = sharing.slice();
        while (waiting.length > 0) {
            const each = room / waiting.length;
            const settled = waiting.filter(table => table.fullHeight <= each || table.heightFor(2.5) >= each);
            for (const table of settled) {
                heights.set(table, Math.min(table.fullHeight, Math.max(each, table.heightFor(2.5))));
                room -= heights.get(table);
            }
            if (settled.length === 0) {
                for (const table of waiting)
                    heights.set(table, each);
                return;
            }
            waiting = waiting.filter(table => !settled.includes(table));
        }
    }

    Column {
        id: column

        width: EaStyle.Sizes.sideBarWidth

        // Another child than a group, such as a page's text, has no other way to say its height.
        onHeightChanged: if (!sideBarColumn.underway)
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
            groups: sideBarColumn.above
        }
        SideBarLine {
            id: lineBelow
            objectName: "sideBar.lineBelow"
            column: sideBarColumn
            groups: sideBarColumn.below
            atBottom: true
        }
    }
}
