// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import edi.app

// The standard fitting sequence's result as edi wrote it from the fit records (ADR-0124 §1): the same card for every
// provider, whatever the model says about it. A finished fit's stages are tables, drawn as a reply's are, with a link to the
// Report page for the values.
Column {
    id: card
    property var payload: ({})
    property AssistantViewModel assistant: null
    property color chatBackgroundColor: EaStyle.Colors.appBarBackground
    // Claude's and Copilot's rows may name the tool with their own prefix (mcp__edi__…, edi-…).
    // edi's own tool name (ediTool) is set for every provider; a provider's spelling may differ or be absent.
    readonly property bool sequence: !!payload && (payload.ediTool === "run_fit_sequence" || (typeof payload.tool === "string" && payload.tool.endsWith("run_fit_sequence")))
    readonly property var outcome: sequence && payload.nativeOutcome ? payload.nativeOutcome : null
    readonly property string plain: outcome && typeof outcome.report_table === "string" ? outcome.report_table : ""
    // An older conversation saved the report as text, or its tables with every value and a link: shown as a new one is.
    function current(report) {
        return report.length > 0 ? ApplicationInfo.savedFitReport(report, Session.project ? Session.project.fit : null) : "";
    }
    readonly property string saved: current(plain)
    readonly property string table: saved.length > 0 ? "" : plain
    // The fit's step keeps its tables for when its details are opened, also when a row after the steps shows them.
    property bool opened: false
    readonly property string stored: !!payload && (sequence || payload.type === "fitSequenceReport") && typeof payload.report_tables === "string" ? payload.report_tables : sequence && opened && typeof payload.opened_report_tables === "string" ? payload.opened_report_tables : ""
    readonly property string tables: stored.length > 0 ? current(stored) : saved
    // The values are on the Report page, linked only while that page shows this fit's own result.
    readonly property bool linked: !!payload && typeof payload.result_key === "string" && payload.result_key.length > 0 && !!Session.project && Session.project.fit.resultKey === payload.result_key
    readonly property bool shown: table.length > 0 || tables.length > 0
    signal reportRequested(string link)
    visible: shown
    spacing: EaStyle.Sizes.fontPixelSize * 0.25
    EaElements.Label {
        visible: card.table.length > 0
        width: card.width
        font.bold: true
        wrapMode: Text.Wrap
        text: qsTr("Standard fit")
    }
    TextEdit {
        visible: card.table.length > 0
        width: card.width
        readOnly: true
        selectByMouse: true
        textFormat: TextEdit.PlainText
        wrapMode: TextEdit.Wrap
        color: EaStyle.Colors.themeForeground
        font.family: EaStyle.Fonts.monoFontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
        text: card.table
    }
    Loader {
        active: card.tables.length > 0
        visible: active
        width: card.width
        sourceComponent: AssistantMessage {
            assistant: card.assistant
            chatBackgroundColor: card.chatBackgroundColor
            kind: "assistant"
            text: card.linked ? card.tables + "\n[" + qsTr("Open Report page") + "](edi:report)\n" : card.tables
            status: "completed"
            onReportRequested: (sourceRowId, link) => {
                if (card.linked)
                    card.reportRequested(link);
            }
        }
    }
}
