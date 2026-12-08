// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// After a magnetic Add from the pattern chart: each added structure with its name and BNS symbol (owner, 2026-11-28: no
// note). Nothing stays on the chart once it closes.
AppDialog {
    id: dialog
    objectName: "chart.findK.addedDialog"

    // One entry per added structure, in the order of its groups: {name, symbol, fullOrder}.
    property var entries: []
    signal openStructure

    // As wide as its content, as a sent feedback dialog is: the longest entry, at least the app's 20 units and at
    // most a message dialog's line (AppSizes.messagesDialogContentWidth); the dialog itself widens to its button row,
    // and keeps the standard padding. AppDialog centres it on whole pixels (owner, 2026-11-28: too wide, then too
    // narrow).
    title: qsTr("Magnetic structures added")
    contentWidth: Math.min(AppSizes.messagesDialogContentWidth, Math.max(AppSizes.unit * 20, entriesWidth))
    readonly property real entriesWidth: {
        let widest = 0;
        for (const entry of dialog.entries)
            widest = Math.max(widest, entryMetrics.advanceWidth(`${entry.name} · ${entry.symbol}`));
        return Math.ceil(widest);
    }
    FontMetrics {
        id: entryMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    contentHeight: column.implicitHeight
    onClosed: destroy()

    Column {
        id: column
        width: dialog.contentWidth
        spacing: Math.round(EaStyle.Sizes.fontPixelSize * 0.75)
        Repeater {
            model: dialog.entries
            delegate: EaElements.Label {
                id: structureLabel
                required property var modelData
                required property int index
                width: column.width
                elide: Text.ElideRight
                objectName: `chart.findK.added.${index}`
                text: `${modelData.name} · ${modelData.symbol}`
                // Chosen order only was asked, but this group is not the isotropy subgroup of an order parameter.
                HoverHandler {
                    id: hover
                }
                EaElements.ToolTip {
                    text: qsTr("full order: this group has no order parameter to keep, so every mode is kept")
                    requested: hover.hovered && structureLabel.modelData.fullOrder
                }
            }
        }
    }

    // Close and Open in Structure page in the standard button row at the right.
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: "chart.findK.addedDialog.close"
            fontIcon: "ed:close"
            text: qsTr("Close")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        EaElements.Button {
            objectName: "chart.findK.openStructure"
            fontIcon: "ed:structure"
            text: qsTr("Open in Structure page")
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            onClicked: {
                dialog.close();
                dialog.openStructure();
            }
        }
    }
}
