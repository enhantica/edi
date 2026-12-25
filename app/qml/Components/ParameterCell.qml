// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// One parameter as a table cell (the base's ListViewParameter, as the original's tables use its TableViewParameter): the
// value rounded by its uncertainty, bold when free, the vary toggle in the context menu; a typed value
// goes through the core (ParameterItem.value -> assign_value); a refused one (typed text that is not a
// number, or a value the core refuses) shows why and the cell returns to the model's value, as
// ParameterField does; and, as there, a parameter the space group fixes or ties (edi ADR-0019) is shown
// read-only, with the value symmetry implies and its mark, and still opens its popup (the owner, 2026-12-16). A
// value outside its admissible range — a fit writes its values unchecked — is red, its tooltip naming the range.
EaComponents.ListViewParameter {
    id: cell

    errorTitle: qsTr("s.u.")
    fitTitle: qsTr("Free")

    property ParameterItem item: null
    // The value shown as usual, free in green bold, with its context menu (free or fixed), but not typed into: an
    // auto-estimated background's points or terms (the owner, 2026-10-20). readOnly would grey it and hide the toggle.
    property bool locked: false
    // Whether the page lets the value be edited here (a page whose positions come from modes does not): a cell that is
    // not, or whose parameter symmetry fixes, is read-only text, never disabled, so its popup and tooltip still open on
    // every parameter (the owner, 2026-12-16).
    property bool active: true
    readonly property bool usable: active && refinable
    // While a fit runs every parameter cell reads only: its popup opens and shows the value, and nothing in it or in
    // the cell edits, until the fit ends or is stopped (the owner, 2026-12-11).
    readonly property bool fitRunning: Session.project !== null && Session.project.fit !== null && Session.project.fit.running
    editsLocked: fitRunning
    // A derived value can use the disabled appearance instead of a fit-status color.
    property bool muteDisabledValue: false
    // No inline editing from a mouse press: a click opens the popup (ADR-0103 decision 6).
    activeFocusOnPress: false
    // A cell locked while it has the focus keeps it until the focus moves: Qt refuses to take it from the focused item.
    activeFocusOnTab: usable && !(locked || fitRunning) || activeFocus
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
    fit: usable && item !== null && item.free && canFit
    // Without measured data in any experiment nothing is fitted, so the free toggle is disabled (edi ADR-0046).
    readonly property bool measured: Session.project === null || Session.project.fit.measured
    Binding {
        target: cell.fitCheckBox
        when: cell.fitCheckBox !== null
        property: "enabled"
        value: cell.measured && !cell.fitBlocked && !cell.fitRunning
    }

    // The column's alignment, unless the value is wider than the cell: then it shows from its start and clips at
    // the end, without an ellipsis (ADR-0029).
    property int columnAlignment: Text.AlignHCenter
    // The most significant digits of a value without an uncertainty (NumberText.shown).
    property int significantDigits: 6
    // The room for the digits: the mark after them takes its own width, kept in the right padding (the columns hold
    // it besides), so the text is laid out in the room the mark leaves and the two sit together where the text alone did.
    // The mark always stands whole (the owner, 2026-12-08): in a narrow column the number gives way, first by its digits,
    // then cut at the mark.
    readonly property real markWidth: Math.ceil(mark.implicitWidth)
    readonly property real badgeSpace: markWidth
    rightPadding: padding + badgeSpace
    readonly property real room: width - leftPadding - rightPadding
    // The value as the project file and the Text tab spell it (edi ADR-0051); a parameter the dictionary does not know
    // by the app's rule for numbers.
    readonly property bool written: item !== null && item.fileValue !== ""
    readonly property string valueText: NumberText.shown(item, significantDigits)
    // Set from the changes it follows rather than bound, and only once the table has given the cell its column's width:
    // until then the cell is as wide as its own text, which fits, and following that width back to the text would loop.
    property string shownValue: valueText
    function refit() {
        ApplicationInfo.parameterCellRefit();
    }
    onRoomChanged: refit()
    onValueTextChanged: refit()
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
    readonly property string fullText: shownValue
    readonly property FontMetrics fullMetrics: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        font.bold: cell.fit
    }
    // A value wider than its cell shows fewer digits, then two digits times a power of ten, never a smaller font
    // (NumberText.rowValue; the owner, 2026-11-22 and 2026-12-16; ADR-0017 §21). The popup and the hover text keep
    // every digit.
    // The value as written, at the full size, and its padding: the column fits its content, never the field's
    // background (the owner, 2026-11-23). A width that followed a shortened text would change the room it is
    // shortened for. The mark's room is its fixed space, not the reserve, which follows the cell's own width.
    // A table keeps at least its cell margin at the right.
    implicitWidth: Math.ceil(NumberText.renderedWidth(valueText, fullMetrics)) + leftPadding + Math.max(padding + markWidth, AppSizes.tableCellMargin)
    font.pixelSize: EaStyle.Sizes.fontPixelSize
    readonly property bool overflows: contentWidth > width - leftPadding - rightPadding
    horizontalAlignment: overflows ? Text.AlignLeft : columnAlignment
    clip: true

    // The value as edited, every digit stored; a cell left as it was changes nothing.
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
    // A free value is in the fitted text role, the one green token (EaStyle.Colors.green; the owner, 2026-10-22).
    // A value a constraint or another value gives is grey, a shared one indigo, read-only or not, each after its
    // mark (edi ADR-0116; the owner, 2026-12-08).
    readonly property color inkColor: !usable && muteDisabledValue ? EaStyle.Colors.textReadOnly : warned ? EaStyle.Colors.red : valueBadge.constrained ? EaStyle.Colors.textReadOnly : item && item.shared ? AppColors.shared : !usable ? EaStyle.Colors.textReadOnly : item && item.free && canFit ? EaStyle.Colors.textFitted : EaStyle.Colors.textEditable
    // The input cuts its text at the cell's edge, under the mark: a text cut at the mark is drawn by CutValue instead.
    readonly property bool cut: overflows && mark.visible
    color: cut ? "transparent" : inkColor
    readOnly: !usable
    Loader {
        anchors.fill: parent
        active: cell.cut
        sourceComponent: Component {
            CutValue {
                host: cell
                lineTop: mark.lineTop(cell)
                color: cell.inkColor
            }
        }
    }

    // The mark after a shared, constrained, symmetry-set or computed value (ValueBadge): drawn after the idle text, in
    // the value's colour (ValueMark); the tooltip says what it means.
    readonly property ValueBadge valueBadge: ValueBadge {
        item: cell.item
    }
    ValueMark {
        id: mark
        badge: cell.valueBadge
        color: cell.inkColor
        pixelSize: cell.font.pixelSize
        // After the idle text only, never beside the text being edited.
        visible: !cell.activeFocus && cell.valueBadge.shown
        x: mark.textEnd(cell)
        y: mark.lineTop(cell)
    }
    // The help the hover text shows: a caller's where it sets `helpToolTip`, else the item's label and `.edi` name
    // (edi ADR-0051), then the mark's words on a line of their own.
    readonly property string helpText: {
        const help = cell.helpToolTip && cell.ToolTip.text !== "" ? cell.ToolTip.text : cell.item !== null ? cell.item.toolTip : "";
        return valueBadge.title === "" ? help : help === "" ? valueBadge.title : help + "\n" + valueBadge.title;
    }

    // The menu opens under the cell, where the tooltips would cover it.
    readonly property bool popupOpen: contextMenu?.visible ?? false
    // The cell takes no focus from a press, so its popup makes the row current, as a click on any other cell does.
    onPopupOpenChanged: {
        if (!popupOpen)
            return;
        for (let above = cell.parent; above !== null; above = above.parent) {
            if (above instanceof TableRow) {
                (above as TableRow).activated();
                return;
            }
        }
    }
    // The cell's one ordinary popup (edi ADR-0076 point 6), on hover without focus and never while warned: a caller's
    // help where it sets `helpToolTip`, else the item's label and `.edi` name (edi ADR-0051). While the cell draws the value
    // smaller or cut, every digit of the value shows instead of the name, and above a caller's help where the tooltip level
    // allows help. With room but fewer digits than the number has, they show above the name or the help, and alone where the
    // level hides those. The mark's words stay under the value in every form, and show with the value where the level
    // hides help: what the mark means is data about the value, not help.
    // It is made only when it can show: a table makes and drops whole rows to measure them, and a popup per cell was a
    // third of a row's cost.
    readonly property bool reduced: !activeFocus && (shownValue !== valueText || contentWidth > width)
    readonly property bool rounded: hovered && !activeFocus && NumberText.hidesDigits(item, valueText)
    readonly property string fullValue: item !== null ? NumberText.plainFull(item.value) : valueText
    Loader {
        anchors.fill: parent
        active: cell.hovered && !cell.activeFocus && !cell.warned && !cell.popupOpen
        sourceComponent: Component {
            EaElements.ToolTip {
                readonly property bool ownHelp: cell.helpToolTip && cell.ToolTip.text !== ""
                readonly property bool helpAllowed: EaGlobals.Vars.toolTipAllowed(selfExplanatory, !cell.usable)
                readonly property bool valueAlone: cell.reduced && !(ownHelp && helpAllowed) || (cell.rounded || cell.valueBadge.shown) && !helpAllowed
                text: valueAlone ? (cell.valueBadge.title === "" ? cell.fullValue : cell.fullValue + "\n" + cell.valueBadge.title) : EaGlobals.Vars.toolTipComposed(cell.helpText, cell.fullValue, cell.reduced || cell.rounded)
                requested: cell.hovered && !cell.activeFocus && !cell.warned && !cell.popupOpen
                // The value in full is data, shown at every tooltip level; help follows the level.
                data: valueAlone
            }
        }
    }

    // The value and its uncertainty as text, by the app's one rule for numbers in cells (NumberText).
    parameter: item ? {
        "value": cell.shownValue,
        "error": item.suUndefined ? "" : cell.written ? item.fileSu : item.hasUncertainty ? NumberText.error(item.uncertainty, 0, item.value) : "",
        "errorReason": item.suUndefined ? item.suReason : "",
        "enabled": cell.usable,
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
        // Text typed into a cell that had the focus when the fit started is dropped, not applied.
        if (cell.fitRunning) {
            resetEditorText();
            return;
        }
        ApplicationInfo.editorCommit(ApplicationInfo.ParameterCellEditor);
    }
    onFitToggled: checked => ApplicationInfo.parameterEditorFitToggled(checked)

    // The parameter's menu (ADR-0103 decision 6): the base cell's own menu (ListViewParameter), opened by a single
    // click or Enter at the cell as well as by a right click, with the value in a full-width editor (the form field's,
    // with its units, s.u. and checks) and the range beside it; Escape closes it, the hover tooltip stays.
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
            // A value the cell only shows (one symmetry sets, an auto background's) is not typed into here either.
            readOnly: !cell.usable || cell.locked || cell.fitRunning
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
