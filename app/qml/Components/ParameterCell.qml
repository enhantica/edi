// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// One parameter as a table cell (the base's ListViewParameter, as the original's tables use its TableViewParameter): the
// value rounded by its uncertainty, bold when free, the vary toggle in the context menu; a typed value
// goes through the core (ParameterItem.value -> assign_value); a refused one (typed text that is not a
// number, or a value the core refuses) shows why and the cell returns to the model's value, as
// ParameterField does; and, as there, a parameter the space group fixes or ties (edi ADR-0019) is shown
// disabled, with the value symmetry implies. A value outside its admissible range — a fit writes its
// values unchecked — is red, its tooltip naming the range.
EaComponents.ListViewParameter {
    id: cell

    errorTitle: qsTr("s.u.")
    fitTitle: qsTr("Free")

    property ParameterItem item: null
    // The value shown as usual, free in green bold, with its context menu (free or fixed), but not typed into: an
    // auto-estimated background's points or terms (the owner, 2026-10-20). readOnly would grey it and hide the toggle.
    property bool locked: false
    // A derived value can use the disabled appearance instead of a fit-status color.
    property bool muteDisabledValue: false
    // No inline editing from a mouse press: a click opens the popup (ADR-0103 decision 6).
    activeFocusOnPress: false
    // A cell locked while it has the focus keeps it until the focus moves: Qt refuses to take it from the focused item.
    activeFocusOnTab: !locked || activeFocus
    // Why the last typed text was refused before reaching the core; the core's own refusal is the item's.
    property string typedRefusal: ""
    readonly property string refusal: typedRefusal !== "" ? typedRefusal : item !== null ? item.lastError : ""
    readonly property bool outsideRange: item !== null && item.outsideRange
    // Why the value is red: refused, or outside its range. Its own binding, so a cell that gives the attached
    // tooltip help text (the ADP cells) keeps the warning and its style.
    readonly property string warningText: refusal !== "" ? refusal : outsideRange ? qsTr("Outside its range, %1 to %2").arg(item.minimum).arg(item.maximum) : item !== null ? item.domainWarning : ""
    readonly property bool refinable: item === null || item.refinable
    // A flag the fit cannot use now and the cell keeps as it is (a Le Bail or Pawley structure's scale, edi ADR-0114):
    // the value is drawn fixed and its Free box is shown disabled. Switching back to Rietveld uses the flag again.
    property bool fitBlocked: false
    // The fit toggle where a fit can vary the value, or while it is free so the flag can be cleared (edi ADR-0053).
    readonly property bool canFit: item === null || !fitBlocked && (item.fittable || item.free)
    // The font used to fit the displayed text cannot depend on the map holding that text.
    fit: item !== null && item.free && canFit
    // Without measured data in any experiment nothing is fitted, so the free toggle is disabled (edi ADR-0046).
    readonly property bool measured: Session.project === null || Session.project.fit.measured
    Binding {
        target: cell.fitCheckBox
        when: cell.fitCheckBox !== null
        property: "enabled"
        value: cell.measured && !cell.fitBlocked
    }

    // The column's alignment, unless the value is wider than the cell: then it shows from its start and clips at
    // the end, without an ellipsis (ADR-0029).
    property int columnAlignment: Text.AlignHCenter
    // The most significant digits of a value without an uncertainty (NumberText.parameter).
    property int significantDigits: 6
    // With fitDigits, the text is made smaller when its significant digits would not fit the cell, so all of them show
    // (a beta component's small values). Measured at the full size, in the cell's family and weight; only a fitDigits
    // cell measures for this, as every value change runs these bindings again in every cell.
    property bool fitDigits: false
    // The room for the digits: the badge glyph after them takes its own advance (the columns hold it besides).
    readonly property real badgeSpace: valueBadge.glyph === "" ? 0 : Math.ceil(fullMetrics.advanceWidth(valueBadge.glyph))
    readonly property real room: width - leftPadding - rightPadding - badgeSpace
    // The value as its rule writes it, and as the cell shows it: in scientific notation when that text would not fit
    // (NumberText.fitted; the owner, 2026-10-22), unless the cell makes its text smaller instead (fitDigits).
    // The value as the project file and the Text tab spell it (edi ADR-0051); a parameter the dictionary does not know
    // by the app's rule for numbers.
    readonly property bool written: item !== null && item.fileValue !== ""
    // As the file writes it, unless that has more significant digits than the cell shows (the owner, 2026-11-22: at most
    // six): then by the rule for numbers. The full spelling stays in the tooltip and the editor.
    readonly property string valueText: written && NumberText.significantDigitsOf(item.fileValue) <= significantDigits ? item.fileValue : item !== null ? NumberText.parameter(item.value, item.hasUncertainty ? item.uncertainty : 0, significantDigits) : ""
    // Its scientific form: the written token's own digits, every one of them (NumberText.compact); without one, digits
    // that follow the uncertainty and the project's rule when the plain text does not change (9e5 or 9.0e5 for
    // 900000 ± 200000).
    readonly property string narrowText: item === null || fitDigits ? "" : written ? NumberText.writtenNarrow(item.fileValue, item.fileSu) : NumberText.narrowParameter(item.value, item.hasUncertainty ? item.uncertainty : 0, significantDigits)
    // Set from the changes it follows rather than bound, and only once the table has given the cell its column's width:
    // until then the cell is as wide as its own text, which fits, and following that width back to the text would loop.
    property string shownValue: valueText
    function refit() {
        ApplicationInfo.parameterCellRefit();
    }
    onRoomChanged: refit()
    onValueTextChanged: refit()
    onNarrowTextChanged: refit()
    Connections {
        target: cell.fullMetrics
        function onFontChanged() {
            Qt.callLater(cell.refit);
        }
    }
    Component.onCompleted: refit()
    readonly property FontMetrics shownMetrics: FontMetrics {
        font: cell.font
    }
    readonly property string fullText: fitDigits ? valueText : shownValue
    readonly property FontMetrics fullMetrics: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        font.bold: cell.fit && cell.enabled
    }
    // Width scales about linearly with the size; the size found is checked once more, as hinting can differ a pixel.
    readonly property int scaledPixelSize: fitDigits || fullText.includes("×10") ? NumberText.fittedPixelSize(fullText, room, fullMetrics) : EaStyle.Sizes.fontPixelSize
    readonly property FontMetrics scaledMetrics: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: cell.scaledPixelSize
        font.bold: cell.fit && cell.enabled
    }
    // The value as written, at the full size, and its padding: the column fits its content, never the field's
    // background (the owner, 2026-11-23). A width that followed a shortened text would change the room it is
    // shortened for. The badge's room is its fixed space, not the reserve, which follows the cell's own width.
    implicitWidth: Math.ceil(Math.max(NumberText.renderedWidth(valueText, fullMetrics), NumberText.renderedWidth(narrowText, fullMetrics))) + 2 * padding + badgeSpace
    font.pixelSize: activeFocus ? EaStyle.Sizes.fontPixelSize : scaledPixelSize > 1 && scaledPixelSize < EaStyle.Sizes.fontPixelSize && NumberText.renderedWidth(fullText, scaledMetrics) > room ? scaledPixelSize - 1 : scaledPixelSize
    readonly property bool overflows: contentWidth > width - leftPadding - rightPadding
    horizontalAlignment: overflows ? Text.AlignLeft : columnAlignment
    clip: true

    // The value as edited: the same text, so a cell left as it was changes nothing.
    readonly property string editText: written ? item.fileEditValue : item !== null ? NumberText.full(item.value) : value

    // Fitted again once an edit has settled: the column may have changed while the cell was edited.
    onActiveFocusChanged: {
        ApplicationInfo.parameterEditorFocusChanged(ApplicationInfo.ParameterCellEditor);
        // Reached by Tab, the whole value is selected, as in the popup.
        if (activeFocus && (focusReason === Qt.TabFocusReason || focusReason === Qt.BacktabFocusReason))
            selectAll();
        if (!activeFocus)
            Qt.callLater(refit);
    }
    onTextChanged: ApplicationInfo.editorTextChanged()
    // A free value is in the status bar's green, the one green token (EaStyle.Colors.green; the owner, 2026-10-22).
    // A value a user constraint computes is grey, a shared one indigo, read-only or not, each after its badge (edi
    // ADR-0116; the owner, 2026-12-08).
    color: !enabled && muteDisabledValue ? EaStyle.Colors.themeForegroundMinor : warned ? EaStyle.Colors.red : item && item.fitGroup === 3 ? EaStyle.Colors.themeForegroundMinor : item && item.shared ? AppColors.shared : !enabled || readOnly ? EaStyle.Colors.themeForegroundMinor : item && item.free && canFit ? EaStyle.Colors.green : EaStyle.Colors.themeForeground

    // The badge after a constrained or shared value: a glyph after the idle text (ValueBadge).
    readonly property ValueBadge valueBadge: ValueBadge {
        item: cell.item
    }

    // The menu opens under the cell, where the tooltips would cover it.
    readonly property bool popupOpen: contextMenu?.visible ?? false
    // The cell's one ordinary popup (edi ADR-0076 point 6), on hover without focus and never while warned: a caller's
    // help where it sets `helpToolTip`, else the value as written when the cell shows it shorter, else the whole text
    // while it overflows, else the item's label and `.edi` name (edi ADR-0051).
    // It is made only when it can show: a table makes and drops whole rows to measure them, and a popup per cell was a
    // third of a row's cost.
    Loader {
        anchors.fill: parent
        active: cell.hovered && !cell.activeFocus && !cell.warned && !cell.popupOpen
        sourceComponent: Component {
            EaElements.ToolTip {
                text: cell.helpToolTip && cell.ToolTip.text !== "" ? cell.ToolTip.text : cell.shownValue !== cell.valueText ? (cell.written ? cell.valueText : NumberText.plainFull(cell.item.value)) : cell.contentWidth > cell.width ? cell.text : cell.item !== null ? cell.item.toolTip : ""
                requested: cell.hovered && !cell.activeFocus && !cell.warned && !cell.popupOpen
                // The value in full, where the cell shows it shortened or cut short, is data; the help text follows the
                // tooltip level.
                data: !(cell.helpToolTip && cell.ToolTip.text !== "") && (cell.shownValue !== cell.valueText || cell.contentWidth > cell.width)
            }
        }
    }

    enabled: refinable
    // The value and its uncertainty as text, by the app's one rule for numbers in cells (NumberText).
    parameter: item ? {
        "value": cell.shownValue + valueBadge.glyph,
        "error": cell.written ? item.fileSu : item.hasUncertainty ? NumberText.error(item.uncertainty, 0, item.value) : "",
        "enabled": cell.refinable,
        "fittable": cell.canFit || cell.fitBlocked,
        "fit": cell.fit,
        "category": item.category,
        "fullName": ParameterNames.fullName(item),
        "name": item.name,
        "url": Session.documentationUrl(item.uid).toString(),
        "units": item.displayUnits
    } : ({
            "value": ""
        })

    warned: warningText !== ""
    // A help text set as `ToolTip.text` shows in the cell's popup above (never the attached tooltip Qt draws in its
    // own style).
    property bool helpToolTip: false
    ToolTip.text: warningText
    Loader {
        anchors.fill: parent
        active: cell.warned && !cell.popupOpen && (cell.hovered || cell.activeFocus)
        sourceComponent: Component {
            WarningToolTip {
                text: cell.warningText
                requested: cell.warned && !cell.popupOpen && (cell.hovered || cell.activeFocus)
            }
        }
    }

    readonly property var editOwner: Session.project
    property var ownerToken: ({})
    property var draft: null
    property var commitInProgress: null
    property var editorLife: ({
            alive: true
        })
    property bool assistantEditing: false
    property bool assistantCommitReady: false
    readonly property bool manualEditing: draft !== null && draft.kind === "manual"
    readonly property ParameterItem manualItem: manualEditing ? draft.item : null
    readonly property ParameterItem manualDraftParameter: manualItem
    readonly property bool assistantManualDraft: inputMethodComposing || (draft !== null && (draft.kind !== "assistant" || draft.owner !== ownerToken))
    onEditOwnerChanged: ApplicationInfo.editorRetireOwner()
    onObjectNameChanged: ApplicationInfo.editorRetireOwner()
    Component.onDestruction: ApplicationInfo.editorDestroyed()
    onItemChanged: ApplicationInfo.parameterEditorItemChanged(ApplicationInfo.ParameterCellEditor)
    Binding {
        target: cell
        property: "text"
        // A cell whose parameter went away (an isotropic site's tensor) shows nothing; `value` keeps the last text.
        value: cell.item === null ? "" : cell.activeFocus ? cell.editText : cell.value
        when: cell.draft === null && !cell.assistantEditing && !cell.assistantCommitReady && cell.commitInProgress === null && !cell.inputMethodComposing
        restoreMode: Binding.RestoreNone
    }
    function refreshCleanText() {
        ApplicationInfo.editorRefreshCleanText();
    }
    function rememberManualDraft() {
        ApplicationInfo.editorRememberDraft(ApplicationInfo.ParameterCellEditor);
    }
    onTextEdited: rememberManualDraft()
    onInputMethodComposingChanged: ApplicationInfo.editorCompositionChanged(ApplicationInfo.ParameterCellEditor)
    onValueChanged: ApplicationInfo.editorValueChanged(ApplicationInfo.ParameterCellEditor)
    onEditTextChanged: refreshCleanText()
    function beginAssistantEdit() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.editorBeginAssistantEdit(ApplicationInfo.ParameterCellEditor);
    }
    function allowAssistantCommit() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.editorAllowAssistantCommit(ApplicationInfo.ParameterCellEditor);
    }
    function resetEditorText() {
        ApplicationInfo.parameterEditorReset();
    }
    function cancelAssistantEdit() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.editorCancelAssistantEdit(ApplicationInfo.ParameterCellEditor);
    }
    Keys.onEscapePressed: event => ApplicationInfo.editorEscape(ApplicationInfo.ParameterCellEditor, event)
    // editingFinished owns Return as well as focus loss; accepted is the same
    // Return's second signal and cannot acquire a successor draft.
    onEditingFinished: commit()
    function commit() {
        ApplicationInfo.editorCommit(ApplicationInfo.ParameterCellEditor);
    }
    onFitToggled: checked => ApplicationInfo.parameterEditorFitToggled(checked)

    // The parameter's menu (ADR-0103 decision 6): the base cell's own menu (ListViewParameter), opened by a click, a
    // double click or Enter at the cell as well as by a right click, with the value in a full-width editor (the form
    // field's, with its units, s.u. and checks) and the range beside it; Escape closes it, the hover tooltip stays.
    clickOpensMenu: item !== null
    // The menu's link names the parameter in full (its path), every table alike.
    fullName: item ? item.fullName : ""
    // Its top line's short name in colour with its icons, as the parameter table's, and Shared as the table shows it,
    // in a joint fit only (ADR-0061).
    nameSegments: item ? ParameterNames.segments(item) : []
    sharedShown: measured && Session.project !== null && Session.project.analysis !== null && Session.project.analysis.fittingMode === "joint"
    sharedChecked: item ? item.shared : false
    shareReason: item ? item.shareReason : ""
    onSharedToggled: checked => {
        if (item)
            item.shared = checked;
    }
    readonly property bool modeAmplitude: ParameterNames.isModeAmplitude(item)
    minimumText: item ? ParameterNames.boundText(item, item.minimum) : ""
    maximumText: item ? ParameterNames.boundText(item, item.maximum) : ""
    editorComponent: Component {
        ParameterField {
            id: popupEditor
            objectName: cell.objectName + ".popup.value"
            item: cell.item
            // Typed into here: the popup's own editor opens no popup.
            opensPopup: false
            // No name line over the value: the menu's first column names it (the owner, 2026-11-22).
            label: ""
            Binding {
                target: popupEditor
                property: "placeholderTextColor"
                value: EaStyle.Colors.sideBarButtonForeground
                when: cell.modeAmplitude
            }
            // A locked cell's value (an auto background's) is shown, not typed into, here as in the cell.
            readOnly: cell.locked
            Connections {
                target: cell
                function onEditCancelled() {
                    popupEditor.resetEditorText();
                }
            }
        }
    }
    Keys.onReturnPressed: event => {
        if (!cell.manualEditing && cell.item !== null) {
            cell.openContextMenu(cell);
            event.accepted = true;
        } else {
            event.accepted = false;
        }
    }
}
