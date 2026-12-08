// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Tutorials (Home): one row per built-in tutorial (app/tutorials/manifest.json), the list growing as tutorials are
// added, drawn as the Examples list draws an example: number, title with its chips and a one-line description
// (ExampleCell), under the Examples list's filters (ExampleFilters), which filter the tutorials by text and by their
// tags. A click anywhere on a row starts its tutorial, as a click on an example opens it; the tutorial shows its
// steps one at a time (TutorialPanel).
AppDialog {
    id: dialog

    readonly property var tutorials: ApplicationInfo.tutorials()
    readonly property ExampleListModel catalogue: ApplicationInfo.tutorialCatalogue

    // A description's width in the list's font.
    function textWidth(text) {
        return detailMetrics.advanceWidth(text ?? "");
    }
    function tutorialNamed(id) {
        return dialog.tutorials.find(tutorial => tutorial.id === id);
    }

    // Wide enough for the longest description and the widest tag row on one line (cell margins included), up to about
    // 80 % of the window and never wider than 45 em, where every description fits one line (the owner, 2026-12-02;
    // tst_tutorials_one_line.qml). Below that a description wraps (the owner, 2026-11-10) and so do the tags, a line
    // lower, rather than being cut short (the owner, 2026-11-11).
    readonly property real longestDetail: {
        if (detailMetrics.font.pixelSize <= 0)
            return 0;
        return Math.max(0, ...dialog.tutorials.map(tutorial => dialog.textWidth(tutorial.description)));
    }
    readonly property real cellMargins: EaStyle.Sizes.fontPixelSize * 2.5
    readonly property real neededWidth: Math.max(dialog.longestDetail, tagWidths.widest) + dialog.cellMargins
    property real widthCap: AppSizes.messagesDialogContentWidth
    readonly property bool wraps: dialog.longestDetail + dialog.cellMargins > dialog.contentWidth + 0.5
    readonly property bool tagsWrap: tagWidths.widest + dialog.cellMargins > dialog.contentWidth

    objectName: "tutorials"
    title: qsTr("Tutorials")
    standardButtons: Dialog.Close
    contentWidth: Math.min(Math.max(AppSizes.messagesDialogContentWidth, dialog.neededWidth), dialog.widthCap)
    // The cap read from the window as the dialog opens, not bound to it: the dialog's own size feeds the window's
    // overlay, so a binding would loop.
    onAboutToShow: {
        dialog.widthCap = Math.max(AppSizes.messagesDialogContentWidth, Math.min(EaStyle.Sizes.fontPixelSize * 45, (Overlay.overlay ? Overlay.overlay.width : 0) * 0.8));
        // The list as tall as the page area leaves, so the dialog stays below the app bar and above the status bar.
        const page = (Overlay.overlay ? Overlay.overlay.height : 0) - 2 * (EaStyle.Sizes.appBarHeight + EaStyle.Sizes.fontPixelSize);
        dialog.listRoom = Math.max(table.tableRowHeight * 2.5, page - (dialog.implicitHeight - table.height));
    }
    // The list's height the window leaves, read as the dialog opens (as the width cap).
    property real listRoom: 1e6
    contentHeight: content.implicitHeight

    TagRowsWidth {
        id: tagWidths
        model: dialog.catalogue
    }

    // The descriptions' font, as a label draws it.
    FontMetrics {
        id: detailMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    Column {
        id: content

        width: dialog.contentWidth
        spacing: AppSizes.groupContentSpacing

        ExampleFilters {
            catalogue: dialog.catalogue
            namePrefix: "tutorials"
            searchHint: qsTr("Search tutorials")
            rowWidth: dialog.contentWidth
        }
        // The base list without the tables' column fitting: its rows are made once, as the list shows, never also for
        // measuring. Six and a half rows tall, the half row showing there is more, and it scrolls through the rest
        // (the owner, 2026-11-10); the height stays while filtering, so the dialog keeps its size.
        EaComponents.ListView {
            id: table

            objectName: "tutorials.list"
            width: dialog.contentWidth
            tableRowHeight: Math.ceil(EaStyle.Sizes.fontPixelSize * ((dialog.wraps ? 7 : 5.5) + (dialog.tagsWrap ? 1.9 : 0)))
            maxRowCountShow: 6
            height: Math.min(table.tableRowHeight * 6.5, dialog.listRoom)
            // Every row built, those below the fold too, so each tutorial's row can be found and scrolled to.
            cacheBuffer: table.tableRowHeight * Math.max(1, dialog.tutorials.length)
            selectable: false
            multiSelection: false
            defaultInfoText: qsTr("No matching tutorials")
            model: dialog.catalogue
            // One column: a lesson's title carries its number (3.1.), and a running number beside it read as a second
            // numbering (the owner, 2026-12-02).
            columnWidths: [EaStyle.Sizes.tableColumnFlex]
            delegate: TableRow {
                id: row

                required property string exampleId
                required property string name
                required property string detail
                required property list<string> tagLabels
                required property list<string> tagIcons
                required property list<string> tagColors
                required property list<string> tagDarkColors
                required property list<string> tagOutlined

                objectName: `tutorials.row.${exampleId}`
                Accessible.description: row.detail

                // The whole row is the tutorial's button: drawn by the row (its hover tint), with the pointing hand.
                T.AbstractButton {
                    objectName: `tutorials.open.${row.exampleId}`
                    parent: row
                    anchors.fill: parent
                    // One tutorial at a time (TutorialPanel).
                    enabled: !AppState.tutorialRunning
                    hoverEnabled: false
                    Accessible.name: row.name
                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    onClicked: {
                        const tutorial = dialog.tutorialNamed(row.exampleId);
                        dialog.close();
                        AppState.tutorialRequested(tutorial);
                    }
                }

                ExampleCell {
                    height: row.height
                    title: row.name
                    tagLabels: row.tagLabels
                    tagIcons: row.tagIcons
                    tagColors: row.tagColors
                    tagDarkColors: row.tagDarkColors
                    tagOutlined: row.tagOutlined
                    detail: row.detail
                    wrapDetail: dialog.wraps
                }
            }
        }
    }
}
