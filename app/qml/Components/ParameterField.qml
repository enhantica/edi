// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// One parameter as an editable field (the base's ParamTextField, as the original's groups use it):
// the value with its uncertainty, the units inside the field, the "vary" toggle in its context menu.
// A value the user typed goes through the core (ParameterItem.value -> assign_value); a refused one
// (typed text that is not a number, or a value the core refuses) shows why and the field returns to
// the model's value. A parameter the space group fixes or ties to another (edi ADR-0019) is shown
// disabled, with the value symmetry implies: no typing, no vary toggle.
EaElements.ParamTextField {
    id: field

    required property ParameterItem item
    property string label: item ? item.shortName : ""
    // What the value means, shown while hovering when nothing is wrong with it.
    property string hint: ""
    // Why the last typed text was refused before reaching the core; the core's own refusal is the item's.
    property string typedRefusal: ""
    readonly property string refusal: typedRefusal !== "" ? typedRefusal : item !== null ? item.lastError : ""
    readonly property bool refinable: item === null || item.refinable
    // The fit toggle where a fit can vary the value, or while it is free so the flag can be cleared (edi ADR-0053).
    readonly property bool canFit: item === null || item.fittable || item.free
    // Without measured data in any experiment nothing is fitted, so the free toggle is disabled (edi ADR-0046).
    readonly property bool measured: Session.project === null || Session.project.fit.measured
    Binding {
        target: field.fitCheckBox
        when: field.fitCheckBox !== null
        property: "enabled"
        value: field.measured
    }
    // A value outside its range (a fit writes its values unchecked) is red with the range, as in a table cell.
    readonly property bool outsideRange: item !== null && item.outsideRange
    readonly property string warningText: refusal !== "" ? refusal : outsideRange ? qsTr("Outside its range, %1 to %2").arg(item.minimum).arg(item.maximum) : item !== null ? item.domainWarning : ""

    // A free value is in the status bar's green, the one green token (EaStyle.Colors.green; the owner, 2026-10-22).
    // A value a user constraint computes is grey, a shared one indigo, read-only or not, each after its badge (edi
    // ADR-0116; the owner, 2026-12-08).
    color: warned ? EaStyle.Colors.red : item && item.fitGroup === 3 ? EaStyle.Colors.themeForegroundMinor : item && item.shared ? AppColors.shared : !enabled || readOnly ? EaStyle.Colors.themeForegroundMinor : item && item.free && canFit ? EaStyle.Colors.green : EaStyle.Colors.themeForeground

    // The badge after a constrained or shared value: a glyph after the idle text, before the units (ValueBadge).
    readonly property ValueBadge valueBadge: ValueBadge {
        item: field.item
    }
    readonly property real badgeSpace: valueBadge.glyph === "" ? 0 : Math.ceil(fullMetrics.advanceWidth(valueBadge.glyph))
    // What the field shows while not edited.
    readonly property string idleText: shownValue + valueBadge.glyph

    enabled: refinable
    // An item of a locked instrument is shown and fixed, not typed into, until the instrument is unlocked (ADR-0129).
    readOnly: !refinable || item !== null && item.instrumentLocked
    // The value and its uncertainty as the project file and the Text tab spell them (edi ADR-0051); a parameter the
    // dictionary does not know by the app's rule for numbers (NumberText).
    readonly property bool written: item !== null && item.fileValue !== ""
    readonly property string exactValue: written ? item.fileValue : item !== null ? NumberText.parameter(item.value, item.hasUncertainty ? item.uncertainty : 0) : ""
    // On a page, as every row of fields shows a value: the popup's text, fewer digits where it does not fit, never a
    // smaller font (NumberText.rowValue; the owner's digits table, 2026-12-10). In the popup the value as the .edi
    // writes it (editText), but a value symmetry fixes as its fraction and a size without broadening as ∞.
    readonly property string pageValue: opensPopup ? NumberText.rowValue(item, written ? item.fileSavedValue : NumberText.full(item.value), room, fullMetrics) : exactValue !== "∞" && (refinable || NumberText.hidesDigits(item, exactValue)) ? editText : exactValue
    parameter: item ? {
        "value": pageValue,
        "error": written ? item.fileSu : item.hasUncertainty ? NumberText.error(item.uncertainty, 0, item.value) : "",
        "enabled": field.refinable,
        "fittable": field.canFit,
        "fit": item.free && field.canFit,
        "category": item.category,
        "fullName": ParameterNames.fullName(item),
        "name": item.name,
        "shortPrettyName": field.label,
        "url": Session.documentationUrl(item.uid).toString(),
        "units": item.displayUnits
    } : ({})

    // In the popup's editor a value wider than the field is drawn smaller while it is not edited, its text unchanged
    // (ADR-0017 §21); a page field keeps its font and shows fewer digits instead (pageValue).
    readonly property string valueText: value
    readonly property real room: width - leftPadding - rightPadding - badgeSpace
    property string shownValue: valueText
    readonly property FontMetrics fullMetrics: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        font.bold: field.font.bold
    }
    font.pixelSize: activeFocus || opensPopup ? EaStyle.Sizes.fontPixelSize : NumberText.fittedPixelSize(shownValue, room, fullMetrics)
    function refit() {
        ApplicationInfo.parameterFieldRefit();
    }
    onRoomChanged: refit()
    onValueTextChanged: refit()

    // The value as edited; a field left as it was changes nothing, so opening and closing the popup keeps every digit
    // stored. The popup starts from the value as the .edi writes it, rounded by its s.u., or in full without one (the
    // owner, 2026-12-10); a page field from every digit stored.
    readonly property string editText: written ? (opensPopup ? item.fileEditValue : item.fileSavedValue) : item !== null ? NumberText.full(item.value) : value

    onActiveFocusChanged: {
        ApplicationInfo.parameterEditorFocusChanged(ApplicationInfo.ParameterFieldEditor);
        // Reached by Tab, the whole value is selected, as in the popup.
        if (activeFocus && (focusReason === Qt.TabFocusReason || focusReason === Qt.BacktabFocusReason))
            selectAll();
    }
    onTextChanged: ApplicationInfo.editorTextChanged()
    Component.onCompleted: ApplicationInfo.parameterEditorCompleted()

    // The base text field owns the popup (edi ADR-0076 point 6): the value in full while shown smaller or with fewer digits
    // than it has, whatever room there is, then the hint,
    // else the item's label and `.edi` name (edi ADR-0051). A warning steps it aside and shows instead.
    warned: warningText !== ""
    // The popup opens under the field, where the tooltips would cover it.
    readonly property bool popupOpen: (popupCell.item as EaComponents.ListViewParameter)?.contextMenu?.visible ?? false
    // A locked instrument item says which file or lock holds it (ADR-0129).
    ToolTip.text: popupOpen ? "" : hint !== "" ? hint : item !== null ? (item.instrumentLocked && item.fitReason !== "" ? item.fitReason : item.toolTip) : ""
    fullText: item !== null ? NumberText.plainFull(item.value) : valueText
    shortened: !popupOpen && !activeFocus && (NumberText.hidesDigits(item, pageValue) || font.pixelSize < EaStyle.Sizes.fontPixelSize || contentWidth > room + badgeSpace)
    // Where the tooltip level hides the base's popup, the value in full still shows, alone: it is data.
    HoverHandler {
        id: valueHover
    }
    EaElements.ToolTip {
        text: field.fullText
        data: true
        requested: valueHover.hovered && field.shortened && !field.warned && !EaGlobals.Vars.toolTipAllowed(field.toolTipSelfExplanatory, !field.enabled)
    }
    WarningToolTip {
        text: field.warningText
        requested: field.warned && !field.popupOpen && (field.hovered || field.activeFocus)
    }

    // A click opens the parameter's popup at the field, its value typed into there, as a table cell's does (the owner,
    // 2026-11-22, "a click on a parameter cell opens the full parameter popup, in every table"; 2026-11-23 for field
    // rows). The popup's own editor sets this false.
    property bool opensPopup: true
    activeFocusOnPress: !opensPopup
    // Loaded by its file, not its type: the cell's popup edits in a ParameterField, and naming each other's types
    // is a cycle the engine refuses.
    Loader {
        id: popupCell
        active: false
        onLoaded: {
            item.visible = false;
            item.width = 0;
            item.height = 0;
            item.objectName = field.objectName + ".menu";
            item.item = Qt.binding(() => field.item);
            item.locked = Qt.binding(() => field.readOnly);
        }
    }
    function openPopup(): void {
        if (!popupCell.active) {
            popupCell.setSource(Qt.resolvedUrl("ParameterCell.qml"));
            popupCell.active = true;
        }
        if (popupCell.item !== null)
            (popupCell.item as EaComponents.ListViewParameter).openContextMenu(field, field);
    }
    // Over the text input, which would otherwise take the press itself.
    MouseArea {
        anchors.fill: parent
        enabled: field.opensPopup && field.item !== null && field.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: field.openPopup()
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
    onItemChanged: ApplicationInfo.parameterEditorItemChanged(ApplicationInfo.ParameterFieldEditor)
    Binding {
        target: field
        property: "text"
        value: field.activeFocus ? field.editText : field.idleText
        when: field.draft === null && !field.assistantEditing && !field.assistantCommitReady && field.commitInProgress === null && !field.inputMethodComposing
        restoreMode: Binding.RestoreNone
    }
    function refreshCleanText() {
        ApplicationInfo.parameterFieldRefreshCleanText();
    }
    function rememberManualDraft() {
        ApplicationInfo.editorRememberDraft(ApplicationInfo.ParameterFieldEditor);
    }
    onTextEdited: rememberManualDraft()
    onInputMethodComposingChanged: ApplicationInfo.editorCompositionChanged(ApplicationInfo.ParameterFieldEditor)
    onValueChanged: ApplicationInfo.editorValueChanged(ApplicationInfo.ParameterFieldEditor)
    onEditTextChanged: refreshCleanText()
    function beginAssistantEdit() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.editorBeginAssistantEdit(ApplicationInfo.ParameterFieldEditor);
    }
    function allowAssistantCommit() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.editorAllowAssistantCommit(ApplicationInfo.ParameterFieldEditor);
    }
    function resetEditorText() {
        ApplicationInfo.parameterEditorReset();
    }
    function cancelAssistantEdit() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.editorCancelAssistantEdit(ApplicationInfo.ParameterFieldEditor);
    }
    Keys.onEscapePressed: event => ApplicationInfo.editorEscape(ApplicationInfo.ParameterFieldEditor, event)
    // editingFinished owns Return as well as focus loss; accepted is the same
    // Return's second signal and cannot acquire a successor draft.
    onEditingFinished: commit()
    function commit() {
        ApplicationInfo.editorCommit(ApplicationInfo.ParameterFieldEditor);
    }
    onFitToggled: checked => ApplicationInfo.parameterEditorFitToggled(checked)
}
