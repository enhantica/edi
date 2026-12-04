// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// What a page runs with, read-only, on its Settings tab: the count is this machine's Performance preference, never
// saved in a project, and the link at its right opens Preferences on that tab (the owner, 2026-11-04, 2026-11-10). Both
// pages show the one Cores for fitting setting.
SideBarGroup {
    id: group

    // Which page shows it; both show Cores for fitting.
    property string shows: "threads"
    readonly property string openKey: "Settings:performance"
    readonly property string threads: !ApplicationInfo.engineThreadsSelectable ? "1" : Preferences.engineThreads > 0 ? String(Math.min(Preferences.engineThreads, ApplicationInfo.engineThreadsMaximum)) : qsTr("Auto · %1").arg(ApplicationInfo.engineThreadsAuto)

    objectName: "group.performance"
    collapsed: !SideBarGroups.isOpen(openKey, group)
    onCollapsedChanged: SideBarGroups.setOpen(openKey, !collapsed, group)
    last: SideBarGroups.isLast(group)
    title: qsTr("Performance")
    icon: "ed:performance"

    // The value on the left and, at the right end, a light link with the Preferences icon that opens that tab (the
    // owner, 2026-11-10: better than a link inside the sentence).
    // One text line high, the link's button no taller than its text, so both sit on the same line and nothing is cut
    // at the group's top (owner record 2026-11-11, item 3).
    Item {
        implicitWidth: EaStyle.Sizes.sideBarContentWidth
        implicitHeight: Math.max(line.implicitHeight, link.contentItem.implicitHeight)
        width: implicitWidth
        height: implicitHeight

        EaElements.Label {
            id: line

            objectName: "performance.line"
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - link.width - EaStyle.Sizes.fontPixelSize
            elide: Text.ElideRight
            text: qsTr("Cores for fitting: %1").arg(group.threads)
        }
        IconLink {
            id: link

            objectName: "performance.preferences"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: parent.height
            topInset: 0
            bottomInset: 0
            topPadding: 0
            bottomPadding: 0
            fontIcon: "ed:preferences"
            text: qsTr("Preferences")
            onClicked: Preferences.openPerformance()
            ToolTip.text: qsTr("Change it on the Performance tab of Preferences, for this computer")
        }
    }
}
