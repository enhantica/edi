// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// What Auto fit did, step by step (the owner, 2026-12-26; edi ADR-0045): the number, whether the step was kept, taken
// back or held a value at its limit, what it fitted, χ² after it, and one line with the reason where there is one.
// Opened from the fit results; a fit without steps has no button for it.
AppDialog {
    id: dialog

    // Rows of FitResultListModel.steps.
    required property var steps
    readonly property real em: EaStyle.Sizes.fontPixelSize
    readonly property real markColumnWidth: AppSizes.iconOnlyColumnWidth
    readonly property real numberColumnWidth: Math.ceil(metrics.advanceWidth("00")) + em
    // Beside the numbers, not over them.
    readonly property real scrollRoom: view.interactive ? em * 0.6 : 0
    readonly property real chiColumnWidth: {
        let widest = metrics.advanceWidth("0000");
        for (const step of dialog.steps)
            widest = Math.max(widest, metrics.advanceWidth(step.chiSquare));
        return Math.ceil(widest) + em * 1.6;
    }
    // As wide as its longest step up to a limit, then the text wraps.
    readonly property real textColumnWidth: {
        let widest = em * 22;
        for (const step of dialog.steps)
            widest = Math.max(widest, metrics.advanceWidth(step.text), metrics.advanceWidth(step.reason));
        return Math.min(Math.ceil(widest) + em, em * 38);
    }

    function markIcon(mark: string): string {
        return mark === "kept" ? "check-circle" : mark === "held" ? "exclamation-triangle" : "undo";
    }
    function markColor(mark: string): color {
        return mark === "kept" ? EaStyle.Colors.green : mark === "held" ? EaStyle.Colors.orange : EaStyle.Colors.themeForegroundMinor;
    }
    function markTip(mark: string): string {
        return mark === "kept" ? qsTr("Kept") : mark === "held" ? qsTr("Held at its limit") : qsTr("Taken back");
    }

    objectName: "fit.steps"
    title: qsTr("Steps of Auto fit")
    standardButtons: Dialog.Ok
    enterAccepts: true
    leftPadding: em
    rightPadding: em
    contentWidth: numberColumnWidth + markColumnWidth + textColumnWidth + chiColumnWidth + 2 * EaStyle.Sizes.borderThickness
    implicitWidth: contentWidth + leftPadding + rightPadding
    contentHeight: frame.height
    onOpened: {
        const ok = standardButton(Dialog.Ok);
        if (ok)
            ok.objectName = "fit.steps.ok";
    }

    FontMetrics {
        id: metrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    Rectangle {
        id: frame

        // A long run scrolls, so the dialog stays on the screen.
        readonly property real room: dialog.parent ? dialog.parent.height - 12 * dialog.em : dialog.em * 40
        width: dialog.contentWidth
        height: header.height + Math.min(rows.height, Math.max(room, dialog.em * 10)) + 2 * EaStyle.Sizes.borderThickness
        color: "transparent"
        border.color: EaStyle.Colors.appBarComboBoxBorder
        border.width: EaStyle.Sizes.borderThickness

        Row {
            id: header
            x: frame.border.width
            y: frame.border.width
            leftPadding: dialog.numberColumnWidth + dialog.markColumnWidth
            EaComponents.ListViewLabel {
                width: dialog.textColumnWidth
                height: EaStyle.Sizes.tableRowHeight
                horizontalAlignment: Text.AlignLeft
                color: EaStyle.Colors.themeForegroundMinor
                text: qsTr("Step")
            }
            EaComponents.ListViewLabel {
                width: dialog.chiColumnWidth
                height: EaStyle.Sizes.tableRowHeight
                horizontalAlignment: Text.AlignRight
                rightPadding: dialog.em * 0.5 + dialog.scrollRoom
                color: EaStyle.Colors.themeForegroundMinor
                text: Session.label("fit_result_bank.chi_square")
            }
        }
        Flickable {
            id: view
            x: frame.border.width
            y: header.y + header.height
            width: frame.width - 2 * frame.border.width
            height: frame.height - header.height - 2 * frame.border.width
            contentHeight: rows.height
            clip: true
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: EaElements.ScrollBar {
                policy: view.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            Column {
                id: rows
                width: view.width

                Repeater {
                    model: dialog.steps
                    delegate: Rectangle {
                        id: row

                        required property var modelData
                        required property int index
                        readonly property bool back: modelData.mark === "taken_back"
                        readonly property real lineTop: (EaStyle.Sizes.tableRowHeight - what.font.pixelSize * 1.4) / 2

                        objectName: `fit.steps.row.${index}`
                        width: rows.width
                        height: words.height + 2 * lineTop
                        color: index % 2 ? EaStyle.Colors.themeBackgroundHovered2 : EaStyle.Colors.themeBackgroundHovered1

                        EaElements.Label {
                            y: row.lineTop
                            width: dialog.numberColumnWidth
                            horizontalAlignment: Text.AlignHCenter
                            color: EaStyle.Colors.themeForegroundMinor
                            text: row.modelData.number
                        }
                        EaElements.Label {
                            objectName: `fit.steps.mark.${row.index}`
                            readonly property var resolvedIcon: EaStyle.Fonts.icon(dialog.markIcon(row.modelData.mark))
                            x: dialog.numberColumnWidth
                            y: row.lineTop
                            width: dialog.markColumnWidth
                            height: what.font.pixelSize * 1.4
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.family: resolvedIcon.family
                            font.styleName: resolvedIcon.style
                            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                            color: dialog.markColor(row.modelData.mark)
                            text: resolvedIcon.text
                            Accessible.name: dialog.markTip(row.modelData.mark)

                            HoverHandler {
                                id: markHover
                            }
                            EaElements.ToolTip {
                                text: dialog.markTip(row.modelData.mark)
                                requested: markHover.hovered
                            }
                        }
                        Column {
                            id: words
                            x: dialog.numberColumnWidth + dialog.markColumnWidth
                            y: row.lineTop
                            width: dialog.textColumnWidth
                            spacing: dialog.em * 0.15
                            EaElements.Label {
                                id: what
                                objectName: `fit.steps.text.${row.index}`
                                width: parent.width
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                color: row.back ? EaStyle.Colors.themeForegroundMinor : EaStyle.Colors.themeForeground
                                text: row.modelData.text
                            }
                            EaElements.Label {
                                objectName: `fit.steps.reason.${row.index}`
                                visible: text !== ""
                                width: parent.width
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                color: EaStyle.Colors.themeForegroundMinor
                                text: row.modelData.reason
                            }
                        }
                        EaElements.Label {
                            objectName: `fit.steps.chi.${row.index}`
                            anchors.right: parent.right
                            anchors.rightMargin: dialog.em * 0.5 + dialog.scrollRoom
                            y: row.lineTop
                            color: row.back ? EaStyle.Colors.themeForegroundMinor : EaStyle.Colors.themeForeground
                            text: row.modelData.chiSquare
                        }
                    }
                }
            }
        }
    }
}
