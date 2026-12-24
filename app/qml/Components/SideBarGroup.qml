// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// A sidebar group: the base's GroupBox, whose height animates only when it folds or unfolds where it can be seen. The
// base animates every change of its height, also content arriving and groups folding while a page is built in the
// background, which kept every sidebar laying out for seconds after a project opened.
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
    readonly property bool iconFits: !inLine || line.shows(sideBarColumn.shiftX(group))
    iconOnly: inLine
    enabled: iconFits
    opacity: iconFits ? 1 : 0
    z: inLine ? 3 : 0
    width: inLine ? line.iconStep : implicitWidth
    // The content keeps its width while the group is an icon.
    rightPadding: EaStyle.Sizes.fontPixelSize - (inLine ? implicitWidth - width : 0)
    transform: Translate {
        x: group.sideBarColumn !== null ? group.sideBarColumn.shiftX(group) : 0
        y: group.sideBarColumn !== null ? group.sideBarColumn.shiftY(group) : 0
    }
    titleOffset: sideBarColumn !== null ? sideBarColumn.titleOffset(group) : 0
    // The line below draws its own upper edge.
    bottomBorder: !last && !(sideBarColumn !== null && sideBarColumn.openGroup === group && sideBarColumn.below.length > 0)
    onVisibleChanged: sideBarColumn?.arrangeLater()
    onPinnedChanged: sideBarColumn?.arrangeLater()
    onOpenHeightChanged: sideBarColumn?.arrangeLater()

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

    // The height the base animates towards (its implicitHeight without the animation).
    readonly property real openHeight: titleArea.height + spacing + contentHeight + bottomPadding
    readonly property real restingHeight: collapsed ? titleArea.height : openHeight
    property bool folding: false

    height: inLine ? titleArea.height : folding ? implicitHeight : restingHeight
    onCollapsedChanged: {
        AppSizes.sideBarFoldedAt = Date.now();
        if (!collapsed && sideBarColumn !== null)
            sideBarColumn.openGroup = group;
        if (!collapsed && Preferences.autoCollapse) {
            for (const other of parent.children) {
                if (other !== group && other.pinned === false && other.collapsible && !other.collapsed)
                    other.collapsed = true;
            }
        }
        if (onScreen && !resting) {
            folding = true;
            foldEnd.restart();
        }
        sideBarColumn?.groupToggled(group);
    }
    // Folded or open at once, as a page made now shows it: no fold for a click to land in.
    property bool resting: false
    function rest(folded) {
        resting = true;
        collapsed = folded;
        resting = false;
        folding = false;
        foldEnd.stop();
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

    // The base's fold animation takes 500 ms.
    Timer {
        id: foldEnd
        interval: AppSizes.sideBarFoldMs
        onTriggered: {
            group.folding = false;
            if (group.sideBarColumn !== null && group.sideBarColumn.openGroup === group)
                group.sideBarColumn.reveal(false);
        }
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
    // An icon in a line has no other text than this, its group's title with the count: shown at every tooltip level, for
    // the pointer and for the keyboard.
    readonly property Loader iconToolTip: Loader {
        parent: group
        active: group.inLine && (group.iconHover.hovered || group.titleArea.visualFocus)
        sourceComponent: EaElements.ToolTip {
            parent: group.titleArea
            text: group.title
            data: true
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
        visible: group.collapsible && group.title !== "" && Preferences.autoCollapse && !group.inLine
        x: group.width - group.rightPadding - width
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
