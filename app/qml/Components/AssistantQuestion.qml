// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import edi.app

// The assistant's pending question: its text is the conversation row just above, so the card holds only the answers.
// Each choice is a numbered box framed like the answer field below it; a click, Enter or Space sends it.
Column {
    id: card
    required property AssistantViewModel assistant
    property bool userTypes: false  // in a text field outside the chat
    // Tab goes from the item before the card through its answers to the item after it.
    required property Item previousItem
    required property Item nextItem
    readonly property Item firstFocusItem: !visible || sending ? null : options.count > 0 ? options.itemAt(0) : answer
    readonly property Item lastFocusItem: !visible || sending ? null : answer.visible ? answer : options.itemAt(options.count - 1)
    visible: assistant.pendingQuestion.question_id !== ""
    spacing: AppSizes.unit * 0.5
    // Sent and waiting for the assistant to read it: nothing on the card can be changed.
    readonly property bool sending: assistant.pendingQuestion.sending === true
    Repeater {
        id: options
        model: card.assistant.pendingQuestion.options || []
        T.AbstractButton {
            id: choice
            required property var modelData
            required property int index
            readonly property bool lit: hovered || visualFocus
            objectName: "assistant.question.option." + index
            width: card.width
            implicitHeight: implicitContentHeight + topPadding + bottomPadding
            padding: EaStyle.Sizes.fontPixelSize * 0.5 + 1
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            enabled: !card.sending
            Accessible.role: Accessible.Button
            Accessible.name: (index + 1) + ". " + modelData.label
            Accessible.description: modelData.description
            KeyNavigation.priority: KeyNavigation.BeforeItem
            KeyNavigation.backtab: index > 0 ? options.itemAt(index - 1) : card.previousItem
            KeyNavigation.tab: index + 1 < options.count ? options.itemAt(index + 1) : answer.visible ? answer : card.nextItem
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: card.assistant.chooseQuestionOption(card.assistant.pendingQuestion.question_id, modelData.id)
            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }
            contentItem: Column {
                spacing: AppSizes.unit * 0.25
                EaElements.Label {
                    id: choiceText
                    width: parent.width
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    font.bold: true
                    color: choice.lit ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                    text: (choice.index + 1) + ".  " + choice.modelData.label
                }
                EaElements.Label {
                    width: parent.width
                    visible: text !== ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: choice.lit ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForegroundMinor
                    text: choice.modelData.description
                }
            }
            background: Rectangle {
                color: choice.lit ? EaStyle.Colors.appBarComboBoxBackgroundHovered : EaStyle.Colors.appBarComboBoxBackground
                border.color: choice.lit ? EaStyle.Colors.themeForegroundHovered : choice.modelData.id === card.assistant.pendingQuestion.recommended ? EaStyle.Colors.themeAccent : EaStyle.Colors.appBarComboBoxBorder
            }
        }
    }
    EaElements.TextField {
        id: answer
        visible: card.assistant.pendingQuestion.allow_free_text === true
        objectName: "assistant.question.answer"
        text: card.assistant.pendingQuestion.draftText || ""
        width: parent.width
        horizontalAlignment: TextInput.AlignLeft
        placeholderText: qsTr("Or write your answer")
        readOnly: card.sending
        Accessible.name: placeholderText
        KeyNavigation.priority: KeyNavigation.BeforeItem
        KeyNavigation.backtab: options.count > 0 ? options.itemAt(options.count - 1) : card.previousItem
        KeyNavigation.tab: card.nextItem
        // Kept as it is typed, so the text survives a card that ends before Enter.
        onTextChanged: card.assistant.setQuestionDraft(card.assistant.pendingQuestion.question_id, text)
        onAccepted: card.assistant.answerQuestion(card.assistant.pendingQuestion.question_id, text)
        // A free answer is written here, never in the message box: the field takes focus as each question shows, except
        // from a text field outside the chat.
        Connections {
            target: card.assistant
            function onPendingQuestionChanged() {
                if (answer.visible && !card.userTypes)
                    answer.forceActiveFocus();
            }
        }
        Component.onCompleted: if (visible && !card.userTypes)
            forceActiveFocus()
    }
    EaElements.Label {
        objectName: "assistant.question.sending"
        visible: card.sending
        color: EaStyle.Colors.themeForegroundMinor
        text: qsTr("Sending…")
    }
}
