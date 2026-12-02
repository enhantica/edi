// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// The standard fitting sequence's result as edi wrote it from the fit records (ADR-0118 §1): the same card for every
// provider, whatever the model says about it.
Column {
    id: card
    property var payload: ({})
    // Claude's and Copilot's rows may name the tool with their own prefix (mcp__edi__…, edi-…).
    // edi's own tool name (ediTool) is set for every provider; a provider's spelling may differ or be absent.
    readonly property bool sequence: !!payload && (payload.ediTool === "run_fit_sequence"
                                     || (typeof payload.tool === "string" && payload.tool.endsWith("run_fit_sequence")))
    readonly property var outcome: sequence && payload.nativeOutcome ? payload.nativeOutcome : null
    readonly property string table: outcome && typeof outcome.report_table === "string" ? outcome.report_table : ""
    readonly property bool shown: table.length > 0
    visible: shown
    spacing: EaStyle.Sizes.fontPixelSize * 0.25
    EaElements.Label {
        width: card.width
        font.bold: true
        wrapMode: Text.Wrap
        text: qsTr("Standard fit")
    }
    TextEdit {
        width: card.width
        readOnly: true
        selectByMouse: true
        textFormat: TextEdit.PlainText
        wrapMode: TextEdit.NoWrap
        color: EaStyle.Colors.themeForeground
        font.family: EaStyle.Fonts.monoFontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
        text: card.table
    }
}
