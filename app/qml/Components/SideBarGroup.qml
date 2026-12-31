// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// A sidebar group: the base's GroupBox, whose place and height its column gives it (SideBarColumn). They move only when a
// group folds or unfolds where it can be seen, in the column's one movement; content that arrives is shown at once.
//
// Opening a group folds the others of its tab (Preferences, Interface), except the pinned ones: the pin at the right
// end of the title keeps a group open (the owner, 2026-11-10). The app folds them here, so the base's own folding is
// off (Preferences.qml). Folded, a group may be one of the icons of its column's line of groups (SideBarColumn): its
// title is then the icon, so whatever presses the title opens the group from there too.
EaElements.GroupBox {
    id: group

    // The sidebar column's scroll bar shows whenever the column is taller than the panel, the cue that a cut group goes
    // on below (the owner, 2026-11-22); set from here, as every sidebar holds groups.
    Component.onCompleted: {
        for (let item = parent; item; item = item.parent) {
            if (item instanceof EaComponents.SideBarColumn) {
                const column = item;
                sideBarColumn = column;
                if (column.ScrollBar.vertical)
                    column.ScrollBar.vertical.policy = Qt.binding(() => column.contentHeight > column.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff);
                column.arrangeLater();
                break;
            }
        }
    }

    property EaComponents.SideBarColumn sideBarColumn: null
    // The line of groups this one is in, or null; how many of the line's icons fit decides whether its own shows.
    readonly property SideBarLine line: sideBarColumn !== null ? sideBarColumn.lineOf(group) : null
    readonly property bool inLine: line !== null
    readonly property int placeInLine: line === null ? 0 : line.groups.indexOf(group)
    readonly property bool iconFits: !inLine || line.shows(placeInLine)

    // Where the column puts it, and where the movement under way began: the top and the height, how far its icon stands
    // from a title's in a line, and how much of the title's text shows.
    property bool placed: false
    readonly property bool held: placed && sideBarColumn !== null
    property real placeY: 0
    property real placeHeight: 0
    property real startY: 0
    property real startHeight: 0
    property real startSlide: 0
    property real startText: 1
    property real startOffset: 0
    property real startUnfolded: 0
    property real startOverlap: 0
    property real placeUnfolded: 0
    readonly property real restSlide: inLine ? line.slideOf(placeInLine) : 0
    readonly property real shownY: held ? sideBarColumn.between(startY, sideBarColumn.restY(group)) : y
    // How much of its height the group after it covers: icons of one line share a row. Its content opens and closes above
    // that, never under the next title.
    readonly property real restOverlap: inLine && placeInLine < line.groups.length - 1 ? titleArea.height : 0
    readonly property real overlap: held ? sideBarColumn.between(startOverlap, restOverlap) : 0
    readonly property real slide: held ? sideBarColumn.between(startSlide, restSlide) : 0
    textShown: held ? Math.max(0, Math.min(1, sideBarColumn.between(startText, inLine ? 0 : 1))) : 1
    unfolded: held ? sideBarColumn.between(startUnfolded, placeUnfolded) : collapsed ? 0 : 1
    function shownPlace(): var {
        return held ? {
            "y": shownY,
            "height": height,
            "slide": slide,
            "text": textShown,
            "offset": titleOffset,
            "unfolded": unfolded,
            "overlap": overlap,
            "tall": tall
        } : null;
    }
    // From where it was, or at its place at once where the column did not show it before.
    function startFrom(now: var, start: var) {
        startY = now ? start(now.y, sideBarColumn.restY(group)) : sideBarColumn.restY(group);
        startHeight = now ? start(now.tall, placeHeight) : placeHeight;
        startSlide = now ? start(now.slide, restSlide) : restSlide;
        startOffset = now ? start(now.offset, sideBarColumn.restOffset(group)) : sideBarColumn.restOffset(group);
        startUnfolded = now ? start(now.unfolded, placeUnfolded) : placeUnfolded;
        startOverlap = now ? start(now.overlap, restOverlap) : restOverlap;
        startText = now ? start(now.text, inLine ? 0 : 1) : inLine ? 0 : 1;
    }

    iconOnly: inLine && textShown < 0.02
    // On its way into a line the title still lies over the line's chevron, once that shows.
    pressedThrough: line !== null && line.foldButton.visible && line.foldButton.enabled ? line.foldButton : null
    // Titles on their way into a line or out of it lie over each other's icons: a press on an icon is its own group's.
    givesWay: pressedThrough !== null || (held && textShown < 1 && !iconOnly)
    function belongsElsewhere(item: Item, point: point): bool {
        if (pressedThrough?.contains(pressedThrough.mapFromItem(item, point)))
            return true;
        if (!held || textShown === 1 || iconOnly)
            return false;
        const pressed = sideBarColumn.iconAt(sideBarColumn.mapFromItem(item, point));
        if (pressed !== null)
            return pressed !== group;
        // The number of the groups that have no place is the line's.
        const more = line?.moreLabel ?? null;
        return more !== null && more.visible && more.contains(more.mapFromItem(item, point));
    }
    enabled: iconFits
    opacity: iconFits ? 1 : textShown
    z: inLine || textShown < 0.98 ? 3 : 0
    width: iconOnly ? line?.iconStep ?? implicitWidth : implicitWidth
    // The content keeps its width while the group is an icon.
    rightPadding: EaStyle.Sizes.fontPixelSize - (iconOnly ? implicitWidth - width : 0)
    transform: Translate {
        x: group.iconOnly ? group.line?.iconX(group.slide) ?? 0 : group.slide
        y: group.held ? group.shownY - group.y : 0
    }
    titleOffset: held ? sideBarColumn.between(startOffset, sideBarColumn.restOffset(group)) : 0
    // The line below, and the last title kept at the bottom edge, draw their own upper edge.
    bottomBorder: !last && !(sideBarColumn !== null && sideBarColumn.openGroup === group && (sideBarColumn.below.length > 0 || sideBarColumn.lastTitle !== null))
    onVisibleChanged: sideBarColumn?.arrangeLater()
    onPinnedChanged: sideBarColumn?.arrangeLater()
    onOpenHeightChanged: sideBarColumn?.heightsChanged()

    // The tables in it, each of which says so itself (DataTable), and its height open without the ones it shows. The
    // positioners of its content are brought up to date first, so the heights read belong together and what a group has
    // made to open counts before it is drawn.
    property var tables: []
    function holdTable(table: var, held: bool) {
        tables = tables.filter(each => each !== table).concat(held ? [table] : []);
        if (sideBarColumn?.removed === false)
            sideBarColumn.arrangeLater();
    }
    // The group is being removed: its functions can no longer be called, which its tables, removed after it, ask first.
    property bool removed: false
    Component.onDestruction: removed = true
    function layOut(item: var) {
        for (const child of item.children)
            if (child.takeHeight === undefined && child.children.length > 0)
                layOut(child);
        if (typeof item.forceLayout === "function" && item.delegate === undefined)
            item.forceLayout();
    }
    function bareHeight(): real {
        layOut(contentItem);
        return openHeight - tables.reduce((sum, table) => sum + (table.visible ? table.height : 0), 0);
    }

    // Enter on a title presses it, as Space does; Left and Right go along a line's icons.
    Keys.onPressed: event => {
        const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter;
        const step = event.key === Qt.Key_Left ? -1 : event.key === Qt.Key_Right ? 1 : 0;
        if (!titleArea.activeFocus || !(enter || (inLine && step !== 0))) {
            event.accepted = false;
            return;
        }
        if (enter)
            titleArea.click();
        else
            sideBarColumn.focusIcon(group, step);
        event.accepted = true;
    }

    // No line under the last group its tab shows, collapsed or not; the line only separates groups (the owner,
    // 2026-12-01 and 2026-12-11). One rule for every group (SideBarGroups.isLast): a group after it that its tab does
    // not list, or that its page hides, does not count.
    last: SideBarGroups.isLast(group)

    property string titleHelp: ""
    titleToolTip: pinHover.hovered || inLine ? "" : titleHelp

    // The name a pin is remembered by, between sessions.
    property string pinKey: objectName
    readonly property bool pinned: pinKey !== "" && Preferences.pinnedGroups.split(",").includes(pinKey)
    function togglePin() {
        const keys = Preferences.pinnedGroups.split(",").filter(key => key !== "" && key !== pinKey);
        if (!pinned)
            keys.push(pinKey);
        Preferences.pinnedGroups = keys.join(",");
    }

    readonly property real openHeight: titleArea.height + spacing + contentHeight + bottomPadding
    readonly property real restingHeight: collapsed ? titleArea.height : openHeight
    // Folding or unfolding where it can be seen, until the column's movement ends.
    property bool folding: false
    readonly property bool opening: folding && !collapsed

    readonly property real tall: held ? sideBarColumn.between(startHeight, placeHeight) : restingHeight
    height: held ? Math.max(titleArea.height, tall - overlap) : restingHeight
    onCollapsedChanged: {
        const column = sideBarColumn;
        if (column !== null)
            ++column.holds;
        if (!collapsed && Preferences.autoCollapse) {
            for (const other of parent.children) {
                if (other !== group && other.pinned === false && other.collapsible && !other.collapsed)
                    other.collapsed = true;
            }
        }
        if (column === null)
            return;
        --column.holds;
        const moved = onScreen && !resting && column.visible;
        folding = moved && column.animated;
        column.groupToggled(group, moved);
    }
    // Folded or open at once, as a page made now shows it: no fold for a click to land in.
    property bool resting: false
    function rest(folded) {
        resting = true;
        collapsed = folded;
        resting = false;
        folding = false;
    }
    // On the current item of every SwipeView it is in (its page and its sidebar tab): a SwipeView keeps the others
    // visible.
    readonly property bool onScreen: {
        const chain = [];
        for (let item = group; item !== null; item = item.parent) {
            if (item instanceof SwipeView && !chain.includes((item as SwipeView).currentItem))
                return false;
            chain.push(item);
        }
        return true;
    }

    // Under the title while it stands over the content or at the sidebar's bottom edge.
    readonly property Rectangle titleShade: Rectangle {
        readonly property bool atBottom: group.sideBarColumn !== null && group.sideBarColumn.lastTitle === group
        parent: group
        visible: group.titleOffset > 0 || atBottom
        y: group.titleOffset
        z: 1
        width: group.width
        height: group.titleArea.height
        color: EaStyle.Colors.contentBackground
        Rectangle {
            y: parent.atBottom ? 0 : parent.height - height
            width: parent.width
            height: EaStyle.Sizes.borderThickness
            color: EaStyle.Colors.appBorder
        }
        // What is under it takes no pointer.
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
        }
    }
    // An icon in a line has no other text than this, its group's title with the count, for the pointer and for
    // the keyboard.
    readonly property Loader iconToolTip: Loader {
        parent: group
        active: group.inLine && (group.iconHover.hovered || group.titleArea.visualFocus)
        sourceComponent: EaElements.ToolTip {
            parent: group.titleArea
            text: group.title
            requested: true
        }
    }
    readonly property HoverHandler iconHover: HoverHandler {
        parent: group
        enabled: group.inLine
    }

    // The pin, at the title's right end, the content's right padding from the edge: grey, the accent colour when on.
    // Held by a property and drawn on the group itself, so it is not part of the content, whose one child sizes it.
    readonly property Item pin: EaElements.Label {
        parent: group
        objectName: group.objectName + ".pin"
        visible: group.collapsible && group.title !== "" && Preferences.autoCollapse && !group.iconOnly
        opacity: group.textOpacity
        x: group.width - group.rightPadding - width - group.slide
        y: group.titleOffset + (group.titleArea.height - height) / 2
        z: 2
        width: EaStyle.Sizes.fontPixelSize * 1.5
        height: group.titleArea.height
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        readonly property var resolvedIcon: EaStyle.Fonts.icon(group.pinned ? "ed:pin-pinned" : "ed:pin-unpinned")
        font.family: resolvedIcon.family
        font.styleName: resolvedIcon.style
        font.pixelSize: EaStyle.Sizes.smallIconPixelSize
        color: group.pinned ? EaStyle.Colors.themeAccent : pinHover.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
        text: resolvedIcon.text

        HoverHandler {
            id: pinHover
            cursorShape: Qt.PointingHandCursor
        }
        TapHandler {
            onTapped: group.togglePin()
        }
        EaElements.ToolTip {
            text: group.pinned ? qsTr("Unpin: fold this group when another opens") : qsTr("Pin: keep this group open when another opens")
            requested: pinHover.hovered
        }
    }
}
