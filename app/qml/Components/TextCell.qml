// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// One editable text cell (the base's ListViewTextInput): shows `value`; `committed` carries what the
// user typed, which the owner writes through its model (the value then comes back from the model). A
// number of a `.edi` item (`uid`) is shown as the project file spells it (edi ADR-0051); the model keeps it
// whole and an unedited cell commits nothing. Names, tokens and whole numbers are shown as they are. A refused commit (text that is not of the kind the cell `accepts`, or
// a value the core refuses) returns the cell to the model's value and shows why, as ParameterField
// does.
EaComponents.ListViewTextInput {
    id: cell

    // The base takes its row's height; a cell made or dropped without a row yet has none.
    height: parent ? parent.height : 0

    property var value: ""
    // The item a numeric cell shows, `category.name`.
    property string uid: ""
    // A number as the file spells it (by the app's rule for numbers without an item), shown by the rule for numbers
    // while it is not edited (a power of ten where that is shorter, NumberText.compact), with the file's spelling, or
    // the number in full without an item, on hover.
    readonly property bool numeric: showsNumber && typeof value === "number" && isFinite(value)
    // Whether the cell shows a value: one that takes numbers, or one its page marks (`numberCell`). A name, an ID, a
    // label or a file name that reads as a number (2104226, 1e5) is not one, and is shown as it is written.
    readonly property bool showsNumber: accepts === "number" || numberCell
    // The row that is checked when it is left, not cell by cell (EntryRow), with the role this cell writes: the text is
    // kept as typed, a number (`numberCell`) or not, and the row says what is wrong with it.
    property EntryRow entryRow: null
    property string entryRole: ""
    readonly property bool entryKept: entryRow !== null && entryRow.waiting
    // Not named `number`: a table takes a cell with a `number` for a NumberLabel and measures that property's text.
    property bool numberCell: false
    // What an empty cell asks for, grey.
    property string prompt: ""
    // A read-only value the program computed (an output category's) is shown by its item's display format instead, as
    // every read-only surface is (edi ADR-0051): rounded, so a value within rounding of zero reads as zero.
    property bool displayed: false
    readonly property string written: numeric ? (uid !== "" ? (displayed ? Session.display(uid, value) : Session.written(uid, value)) : NumberText.plain(value, 8)) : String(value)
    // The number as it is edited, with every digit it has.
    readonly property string edited: numeric && !displayed ? NumberText.plainFull(value) : written
    // The number the cell's text writes, for its shorter forms and the hover text: a ratio shown in percent is 14.32, not 0.1432.
    readonly property real displayNumber: !numeric ? NaN : displayed && uid !== "" ? Session.displayNumber(uid, value) : value
    readonly property real room: width - leftPadding - rightPadding
    // Like ParameterCell, do not bind displayed text back to its own implicit width.
    property string shownValue: written
    readonly property string shown: shownValue
    // A position on the pattern's axis keeps its digits in any column (NumberText.measured).
    property bool whole: false
    // A number shown by its item's display format keeps the zeros it ends with.
    readonly property bool fixedDecimals: displayed
    function refit() {
        ApplicationInfo.textCellRefit();
        if (whole && numeric && !typing)
            shownValue = NumberText.measured(NumberText.compact(written, fixedDecimals), displayNumber);
    }
    onRoomChanged: refit()
    onWrittenChanged: refit()
    onEditedChanged: refit()
    // A number shows by the rule for numbers, and as written while it is edited. One that takes no edit stays fitted to its
    // column in focus too, as all its digits, cut, would read as another number.
    readonly property bool typing: activeFocus && !readOnly
    onTypingChanged: refit()
    // Copied, such a number is whole.
    Keys.onPressed: event => {
        if (readOnly && fitted && selectedText !== "" && event.matches(StandardKey.Copy)) {
            ApplicationInfo.copyText(fullText);
            event.accepted = true;
        }
    }
    onNumericChanged: refit()
    Component.onCompleted: refit()
    // Existing row declarations supply their actual delegate/model/index. The
    // visual parent is the base's internal contentRow, not the data delegate.
    // Original project/row/model/index changes retire a draft's ownership token.
    readonly property var editOwner: Session.project
    property var editMember: null
    property var editModel: null
    property int editIndex: -1
    property string editIdentity: ""
    property var ownerToken: ({})
    property var draft: null
    property var commitInProgress: null
    property var editorLife: ({
            alive: true
        })
    readonly property bool manualEdited: draft !== null && draft.kind === "manual"
    readonly property bool assistantManualDraft: inputMethodComposing || (draft !== null && (draft.kind !== "assistant" || draft.owner !== ownerToken)) || (!assistantEditing && !assistantCommitReady && text !== shown)
    readonly property string editText: shown
    property bool assistantEditing: false
    property bool assistantCommitReady: false

    onEditOwnerChanged: ApplicationInfo.editorRetireOwner()
    onEditMemberChanged: ApplicationInfo.editorRetireOwner()
    onEditModelChanged: ApplicationInfo.editorRetireOwner()
    onEditIndexChanged: ApplicationInfo.editorRetireOwner()
    onEditIdentityChanged: ApplicationInfo.editorRetireOwner()
    onObjectNameChanged: ApplicationInfo.editorRetireOwner()
    onAcceptsChanged: ApplicationInfo.editorRetireOwner()
    onLockedChanged: ApplicationInfo.editorRetireOwner()
    Component.onDestruction: ApplicationInfo.editorDestroyed()

    function rememberManualDraft() {
        ApplicationInfo.editorRememberDraft(ApplicationInfo.TextCellEditor);
    }
    onTextEdited: rememberManualDraft()
    onInputMethodComposingChanged: ApplicationInfo.editorCompositionChanged(ApplicationInfo.TextCellEditor)

    function beginAssistantEdit() {
        ApplicationInfo.editorBeginAssistantEdit(ApplicationInfo.TextCellEditor);
    }
    function allowAssistantCommit() {
        ApplicationInfo.editorAllowAssistantCommit(ApplicationInfo.TextCellEditor);
    }
    function cancelAssistantEdit() {
        ApplicationInfo.editorCancelAssistantEdit(ApplicationInfo.TextCellEditor);
    }
    function cancelTextEdit(event) {
        ApplicationInfo.editorEscape(ApplicationInfo.TextCellEditor, event);
        if (entryRow !== null)
            entryRow.drop();
    }
    // As wide as the whole number, not the shown text: a cell no table has sized (DataTable's measuring rows) takes this
    // width, and a width that followed `shown` would feed back into it.
    implicitWidth: Math.ceil(Math.max(NumberText.renderedWidth(written, metrics), numeric ? NumberText.renderedWidth(NumberText.compact(written, fixedDecimals), metrics) : 0)) + leftPadding + rightPadding
    // A number wider than its cell shows fewer digits, then two digits times a power of ten, while it is not edited,
    // never a smaller font (NumberText.rowValue, in the refit; ADR-0017 §21); so does one a page wrote as text in a cell
    // that shows a value.
    readonly property bool fitted: !typing && (numeric || showsNumber && NumberText.isNumber(shown))
    // A parameter's value as text, as the file writes it, with its uncertainty in brackets: a number to its column.
    property bool parameterValue: false
    font.pixelSize: EaStyle.Sizes.fontPixelSize
    // "text", "number" or "integer": what the cell accepts before anything reaches the model.
    property string accepts: "text"
    // Why the last commit was refused; empty once a commit takes or the value changes.
    property string refusal: ""
    // Read-only but shown as usual, not greyed (an auto-estimated background; the owner, 2026-10-20): nothing can be
    // typed or committed.
    property bool locked: false
    signal committed(string text)

    readOnly: locked
    activeFocusOnPress: !locked
    // A cell locked while it has the focus keeps it until the focus moves: Qt refuses to take it from the focused item.
    activeFocusOnTab: !locked || activeFocus
    // A value on the Info tab, in the read-only role (ADR-0140).
    property bool infoValue: false
    function placeInfo() {
        infoValue = readOnly && ApplicationInfo.sidebarInInfoTab(cell);
    }
    onParentChanged: Qt.callLater(placeInfo)
    onReadOnlyChanged: Qt.callLater(placeInfo)
    // The base's colours, with a locked cell or an Info value kept in the normal colour rather than the read-only grey.
    readonly property color inkColor: enterFlash ? EaStyle.Colors.themeForeground : warned ? EaStyle.Colors.red : !enabled || (readOnly && (!locked || infoValue)) || minored ? EaStyle.Colors.textReadOnly : activeFocus || selected || hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
    // A text too long for its cell (a name in a narrow table) keeps both its ends and a middle ellipsis while it is not
    // edited; the input, which can only cut it, then shows nothing.
    readonly property bool cut: !fitted && !activeFocus && shown !== "" && metrics.advanceWidth(shown) > room + 0.5
    // In a column that widens to its numbers, one it is still too narrow for shows nothing until then.
    property bool waitsForWidth: false
    readonly property bool waiting: waitsForWidth && fitted && room > 0 && metrics.advanceWidth(shown) > room + 0.5
    color: cut ? "transparent" : inkColor
    Loader {
        anchors.fill: parent
        active: cell.cut
        sourceComponent: Component {
            EaElements.Label {
                leftPadding: cell.leftPadding
                rightPadding: cell.rightPadding
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: cell.horizontalAlignment
                elide: Text.ElideMiddle
                font: cell.font
                color: cell.inkColor
                text: cell.shown
                textFormat: Text.PlainText
            }
        }
    }

    // RestoreNone removes the clean binding without assigning text. This is
    // essential for IME preedit, which must survive even before textEdited.
    Binding {
        target: cell
        property: "text"
        value: cell.waiting ? "" : cell.shown
        when: cell.draft === null && !cell.assistantEditing && !cell.assistantCommitReady && cell.commitInProgress === null && !cell.inputMethodComposing
        restoreMode: Binding.RestoreNone
    }
    warned: refusal !== ""
    ToolTip.text: refusal
    // The tooltips are made only when they can show: a table makes and drops whole rows to measure them, and a
    // popup per cell was a third of a row's cost.
    Loader {
        anchors.fill: parent
        active: cell.refusal !== "" && (cell.hovered || cell.activeFocus)
        sourceComponent: Component {
            WarningToolTip {
                text: cell.refusal
                requested: cell.hovered || cell.activeFocus
            }
        }
    }
    readonly property alias fullMetrics: metrics
    FontMetrics {
        id: metrics
        font.family: cell.font.family
        font.bold: cell.font.bold
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        onFontChanged: cell.refit()
    }
    // The base owns the ordinary popup (edi ADR-0076 point 6): a cut name whole, and a number in full, where the
    // cell cannot be clicked into; a click into any other shows every digit.
    fullText: !numeric ? written : NumberText.plainFull(displayNumber)
    shortened: shown !== written || numeric && Number(written) !== displayNumber || waiting || cut || overflows
    fullTextOnHover: cut || readOnly
    onValueChanged: ApplicationInfo.editorValueChanged(ApplicationInfo.TextCellEditor)
    // Qt emits editingFinished and then accepted for the SAME Return. Commit
    // only here: accepted keeps the base's visual feedback, and cannot acquire
    // a newer draft admitted during synchronous publication of this edit.
    // A genuine later Return or focus loss has its own editingFinished.
    onEditingFinished: commit()
    onCommitted: text => {
        if (entryRow !== null)
            entryRow.enter(entryRole, text);
    }
    onAccepted: if (entryRow !== null)
        entryRow.finish(cell)
    Loader {
        anchors.fill: parent
        active: cell.prompt !== "" && cell.text === "" && !cell.activeFocus
        sourceComponent: Component {
            EaElements.Label {
                leftPadding: cell.leftPadding
                rightPadding: cell.rightPadding
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: cell.horizontalAlignment
                font: cell.font
                color: EaStyle.Colors.textPlaceholder
                text: cell.prompt
            }
        }
    }
    // A double click selects the whole text, as the app's other text fields do (the owner, 2026-11-04).
    TapHandler {
        acceptedButtons: Qt.LeftButton
        enabled: !cell.locked && cell.opacity > 0
        onDoubleTapped: cell.selectAll()
    }

    // The same original draft can emit only once while its model publishes.
    // Each genuine text/preedit event installs a new record, even identical text.
    function commit() {
        if (AppState.holds(cell))
            return;
        ApplicationInfo.editorCommit(ApplicationInfo.TextCellEditor);
    }
}
