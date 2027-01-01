// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EasyApplication.Gui.Style as Style
import "../../unit/app/CurrentRowColumns.js" as Columns
import "../../unit/app/RenderedTable.js" as Render
import "../../unit/app/UiInteraction.js" as Ui

Item {
    Component {
        id: application
        Main { width: 1200; height: 900 }
    }

    TestCase {
        id: test
        name: "AssistantRows"
        when: windowShown
        property var app
        property var assistant: Session.assistant
        property var table

        SignalSpy {
            id: selection
            target: Session.assistant
            signalName: "sessionSelectionStarted"
        }

        function test_input_data() {
            const rows = [];
            for (const table of ["assistant.choice.models", "assistant.choice.efforts", "assistant.sessions.list"])
                for (const theme of ["light", "dark"])
                    rows.push({tag: table + "-cells-" + theme, table, theme});
            for (const table of ["assistant.choice.models", "assistant.choice.efforts"])
                rows.push({tag: table + "-escape-light", table, theme: "light", escape: true});
            return rows;
        }

        function visibleControl(root, name) {
            let item;
            tryVerify(() => {
                item = Ui.find(root, name);
                return item && item.enabled && Ui.exposed(item);
            }, 5000, name + " is enabled and exposed");
            return item;
        }

        function click(item) {
            verify(Ui.exposed(item), "The pointer target is visible: " + item.objectName);
            const point = Ui.clickPoint(item);
            const root = item.Window.window.contentItem;
            const at = item.mapToItem(root, point.x, point.y);
            let delay = 0;
            for (let parent = item.parent; parent; parent = parent.parent)
                if (typeof parent.pressDelay === "number")
                    delay = Math.max(delay, parent.pressDelay + 1);
            mouseClick(root, at.x, at.y, Qt.LeftButton, Qt.NoModifier, delay);
        }

        function marked(row) {
            tryCompare(table, "markerRow", row.index, 2000, "The pointer marks the addressed row");
            tryVerify(() => {
                const bars = Render.descendants(table).filter(item =>
                    item.objectName === "currentRowBar" && item.visible && item.opacity > 0);
                return bars.length === 1 && Math.abs(bars[0].mapToItem(row, 0, 0).y) < 0.5;
            }, 2000, "One visible marker aligns with the chosen row");
        }

        function openAssistant(theme) {
            Style.Colors.theme = theme === "dark" ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            app = application.createObject(null);
            verify(app);
            app.show();
            app.requestActivate();
            tryCompare(app, "active", true, 5000, "Input is directed to the main window");
            AppState.open(AppState.Page.Project);
            Ui.waitForWorkflowPage(test, app);
            const toggle = visibleControl(app.contentItem, "assistant.toggle");
            if (!toggle.assistantSelected)
                click(toggle);
            tryCompare(toggle, "assistantSelected", true, 5000, "The real Assistant pane is open");
            compare(assistant.activeProvider.provider, "chatgpt");
            if (!assistant.connected)
                assistant.signIn();
            tryCompare(assistant, "connected", true, 5000, "The offline provider is signed in");
            tryCompare(assistant, "conversationAvailable", true, 5000, "The signed-in conversation is available");
            tryCompare(app.assistantPanel, "opened", true, 5000, "The Assistant sheet finishes opening");
            tryCompare(assistant.models, "count", 2, 5000, "Both offline models are advertised");
            tryCompare(assistant, "canCancel", false, 5000, "The initial Assistant operation has finished");
            compare(Style.Colors.theme, theme === "dark" ? Style.Colors.DarkTheme : Style.Colors.LightTheme);
        }

        function openChooser(name) {
            click(visibleControl(app.assistantPanel.contentItem, "assistant.modelEffort"));
            return visibleControl(Ui.windowRoot(app), name);
        }

        function chooseModelOrEffort(name, escape) {
            const isModel = name === "assistant.choice.models";
            table = openChooser(name);
            const chooser = findChild(app.assistantPanel.contentItem, "assistant.modelEffort.popup");
            verify(chooser, "The choice tables belong to the production chooser");
            tryCompare(chooser, "opened", true, 2000, "The chooser finishes opening before input");
            const title = isModel ? "Model" : "Reasoning effort";
            const heading = table.parent.children.find(item => item.visible && item.text === title);
            verify(heading && Columns.inside(table, heading, table),
                "The selector and label columns belong under " + title);
            verify(heading.mapToItem(table, 0, heading.height).y <= 1,
                "The section heading is above the choice table");

            const property = isModel ? "selectedModel" : "selectedEffort";
            // The case before this one in the same program may have chosen one: this case takes the other.
            const choices = isModel ? {"gpt-6.1-sol": "Offline second model", "gpt-6-luna": "Offline first model"}
                                    : {"high": "High", "medium": "Medium"};
            const id = Object.keys(choices).find(choice => choice !== assistant[property]);
            const oldIndex = table.markerRow;
            verify(oldIndex >= 0, "The initial selection is marked");
            const oldRow = table.itemAtIndex(oldIndex);
            verify(oldRow && oldRow.selector.checked, "The original selector is checked");
            verify(assistant[property] !== id, "The offline choice differs from the original");
            let row;
            tryVerify(() => {
                row = Array.from({length: table.count}, (_, index) => table.itemAtIndex(index))
                    .find(item => item && (isModel ? item.modelId : item.modelData.token) === id);
                return row && Ui.exposed(row);
            }, 2000, "The distinct offline choice has an exposed row");
            const labelName = isModel ? "assistant.choice.model.label." + id : row.choiceId + ".label";
            const label = visibleControl(row, labelName);
            const slots = Columns.cells(row);
            compare(slots.length, 2, "The row has a selector column and a label column");
            verify(Columns.inside(row.selector, slots[0], table), "The radio is in the first column");
            compare(label, slots[1], "The choice text is in the second column");
            compare(label.text, choices[id], "The row shows the name of its own choice");

            if (escape) {
                const point = label.mapToItem(null, label.width / 2, label.height / 2);
                mouseClick(app.contentItem, point.x, point.y);
                verify(assistant.canCancel, "The choice is being sent when Escape comes");
                keyClick(Qt.Key_Escape);
                tryCompare(chooser, "visible", false, 2000, "Escape closes the chooser while a choice is being sent");
                tryCompare(assistant, "canCancel", false, 5000, "The provider confirms the choice after Escape");
                compare(assistant[property], id, "The choice made before Escape applies");
                wait(0);
                verify(!chooser.visible, "The answer to the choice does not open the closed chooser again");
                verify(assistant.connected, "The account stays connected");
                return;
            }
            click(label);
            tryCompare(assistant, property, id, 2000, "The label click selects its own choice");
            const index = row.index;
            tryCompare(table, "markerRow", index, 2000, "Selection moves the marker to the clicked choice");
            tryCompare(assistant, "canCancel", false, 5000, "The provider confirms the new choice");

            const stayedOpen = chooser.opened;
            if (!stayedOpen) {
                tryCompare(chooser, "visible", false, 2000, "The chooser finishes closing before reopening");
                table = openChooser(name);
                tryCompare(chooser, "opened", true, 2000, "The chooser finishes reopening");
            }
            const selected = table.itemAtIndex(index);
            compare(isModel ? selected.modelId : selected.modelData.token, id);
            tryCompare(selected.selector, "checked", true, 2000, "The chosen radio is checked");
            compare(table.itemAtIndex(oldIndex).selector.checked, false, "The prior choice is cleared");
            marked(selected);
            verify(stayedOpen, "The model and reasoning effort chooser stays open after applying a choice");
        }

        function chooseSession() {
            click(visibleControl(app.assistantPanel.contentItem, "assistant.sessions"));
            table = visibleControl(Ui.windowRoot(app), "assistant.sessions.list");
            tryCompare(table, "count", 2, 5000, "Two offline sessions belong to this app");
            tryCompare(assistant, "sessionsLoading", false, 5000, "The two session rows finish loading");
            const row = table.itemAtIndex(1);
            verify(row && Ui.exposed(row), "The second session has an exposed row");
            compare(row.name, "Offline earlier session");
            const thread = "019a0290-0000-7000-9000-000000000001";
            compare(row.threadId, thread);
            const cols = Columns.cells(row);
            const title = cols.find(item => item.text === "Offline earlier session");
            const modified = cols.find(item => item !== title && item.text === row.modified);
            verify(title && modified && row.modified.length > 0, "The title and timestamp are shown");
            compare(Columns.namedError(table, title, "Session"), "");
            compare(Columns.namedError(table, modified, "Last modified"), "");
            verify(table.markerRow !== row.index, "The second session is initially unmarked");

            selection.clear();
            click(title);
            marked(row);
            tryCompare(selection, "count", 1, 2000, "The pointer requests precisely one session");
            compare(selection.signalArguments[0][0], thread, "The request addresses the clicked session");
        }

        function test_input(data) {
            openAssistant(data.theme);
            if (data.table === "assistant.sessions.list")
                chooseSession();
            else
                chooseModelOrEffort(data.table, data.escape === true);
        }

        function cleanup() {
            if (app)
                app.destroy();
        }
    }
}
