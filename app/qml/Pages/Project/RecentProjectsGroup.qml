// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

SideBarGroup {
    id: group
    // The tab's last shown group draws no bottom border (edi ADR-0017 section 3).
    objectName: "group.recentProjects"
    title: qsTr("Recent projects")
    icon: "ed:recent-projects"
    onVisibleChanged: ApplicationInfo.finishUiEvent(13, undefined)
    onCollapsedChanged: ApplicationInfo.finishUiEvent(14, undefined)

    // The sidebar column the group sits in, found from its parents: the table takes the room left under the groups
    // above it, as the Examples table fills the sidebar, and the column scrolls past that.
    property Flickable column: null
    function findColumn() {
        for (let item = parent; item; item = item.parent)
            if (item instanceof Flickable)
                return item;
        return null;
    }
    onParentChanged: column = findColumn()
    Component.onCompleted: column = findColumn()

    // Removes a row. What the browser would delete with it is asked about first; the answer is for the row's project,
    // wherever its row is by then.
    function forget(path: string) {
        const loss = RecentProjects.loss(path);
        if (loss === "") {
            RecentProjects.forget(RecentProjects.rowOf(path));
            return;
        }
        const name = RecentProjects.nameOf(path);
        const consequence = loss === "project" ? qsTr("The project %1 will be deleted from this browser.") : path.startsWith("kept:") ? qsTr("The unsaved changes kept for %1 will be deleted.") : qsTr("The unsaved changes kept for %1 will be deleted. Its files on this computer stay.");
        const dialog = forgetQuestion.createObject(Overlay.overlay, {
            title: loss === "project" ? qsTr("Delete project?") : qsTr("Delete unsaved changes?"),
            consequence: consequence.arg(name),
            answer: yes => {
                const row = RecentProjects.rowOf(path);
                if (yes && row >= 0)
                    RecentProjects.forget(row);
            }
        }) as NoWayBackDialog;
        dialog.open();
    }
    Component {
        id: forgetQuestion
        NoWayBackDialog {
            objectName: "recentProjects.forget"
        }
    }

    Column {
        DataTable {
            id: table

            property real spareHeight: 0

            // From the column's height and where the table starts in it, never from the table's own height, so a
            // new row count cannot move the room it was taken from (as the single-crystal reflection table).
            function place() {
                if (!group.column || !group.column.contentItem || group.collapsed)
                    return;
                const top = mapToItem(group.column.contentItem, 0, 0).y;
                spareHeight = Math.floor(group.column.height - top - group.bottomPadding - EaStyle.Sizes.fontPixelSize);
            }

            objectName: "recentProjects.list"
            Component.onCompleted: Qt.callLater(place)
            Connections {
                target: group.column
                function onHeightChanged() {
                    table.place();
                }
                function onContentHeightChanged() {
                    Qt.callLater(table.place);
                }
            }
            Connections {
                target: group
                function onCollapsedChanged() {
                    Qt.callLater(table.place);
                }
            }
            // The opened project moves to the top and the rows are written anew in place: the current row follows its
            // path, not its old number, or another project would stay marked.
            function markPath(path: string) {
                const row = RecentProjects.rowOf(path);
                if (row >= 0)
                    currentIndex = row;
            }
            Connections {
                target: Session
                function onProjectDirectoryUsed(path) {
                    Qt.callLater(table.markPath, path);
                }
            }
            defaultInfoText: qsTr("No recent projects")
            sourceModel: RecentProjects.rows
            // The status is icons only, so it sits by the remove buttons (the owner, 2026-10-27).
            // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
            columnKinds: ["index", "name", "mark", "control"]
            columnTexts: ["", "label"]
            // The path takes all the width between the number and the status, so it is cut only when it does not fit
            // the row, whatever its first measure (the owner, 2026-11-02).
            // Widths from column types, not rows (ADR-0103 rule 4): the path, which the spread widens.
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: WebFiles.available ? qsTr("Project") : qsTr("Project directory")
                    horizontalAlignment: Text.AlignLeft
                }
                // No title: the icons say found or missing in their tooltips.
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
            }
            delegate: TableRow {
                id: row
                required property string path
                required property string label
                required property bool inBrowser
                required property bool available

                MouseArea {
                    parent: row
                    height: row.height
                    width: row.width - AppSizes.iconColumnWidth - table.rowPadding - EaStyle.Sizes.tableColumnSpacing
                    cursorShape: row.available ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: ApplicationInfo.openProjectRow(true, true)
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                EaComponents.ListViewLabel {
                    objectName: `recentProjects.path.${row.index}`
                    text: row.label
                    horizontalAlignment: Text.AlignLeft
                    // Cut in the middle, so the start and the project's own folder stay readable; the tooltip has the
                    // whole path.
                    elide: Text.ElideMiddle
                    ToolTip.text: row.path
                }
                // Found or missing on disk as an icon, the word in its tooltip, as the experiments' fit column.
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `recentProjects.status.${row.index}`
                    icon: row.available ? FitOutcomes.icon("success") : "ed:messages"
                    iconColor: String(row.available ? EaStyle.Colors.green : EaStyle.Colors.red)
                    toolTip: row.available ? qsTr("Found") : qsTr("Missing")
                }
                EaComponents.ListViewButton {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `recentProjects.remove.${row.index}`
                    fontIcon: "ed:fit-skipped-or-superseded"
                    background: Item {}
                    ToolTip.text: row.inBrowser ? qsTr("Delete from this browser") : row.path.startsWith("kept:") ? qsTr("Delete the unsaved changes") : qsTr("Remove from recent projects")
                    onClicked: group.forget(row.path)
                }
            }
        }
    }
}
