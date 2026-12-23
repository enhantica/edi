// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

// What an editor does with a finished draft: a text cell hands the typed text over, a parameter field writes its
// parameter, and a refused or stale draft writes nothing and says why.
Item {
    id: surface
    width: 600
    height: 200

    Component {
        id: textCell
        TextCell {
            width: 200
            value: "5"
            accepts: "integer"
        }
    }
    Component {
        id: parameterField
        ParameterField {
            width: 200
        }
    }
    SignalSpy {
        id: committed
        signalName: "committed"
    }

    TestCase {
        id: test
        name: "EditorCommit"
        when: windowShown

        function init() {
            Session.closeProject();
        }
        function cleanup() {
            committed.target = null;
            committed.clear();
            Session.closeProject();
        }

        function cellWithDraft(text) {
            const cell = createTemporaryObject(textCell, surface);
            verify(cell !== null, "The text cell is made");
            compare(cell.text, "5", "The cell shows its value");
            committed.target = cell;
            committed.clear();
            cell.text = text;
            cell.rememberManualDraft();
            verify(cell.draft !== null, "The typed text is a draft");
            return cell;
        }
        function fieldWithDraft(text) {
            const project = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project"));
            verify(Session.openProject(project), "The project opens: " + Session.lastError);
            tryVerify(() => !Session.project.calculating, 5000, "The project is ready for an edit");
            const cell = Session.project.currentStructure.cell;
            // The project file gives a = 3.88.
            compare(cell.lengthA.value, 3.88, "The project starts with its saved cell length");
            const field = createTemporaryObject(parameterField, surface, {
                item: cell.lengthA
            });
            verify(field !== null, "The parameter field is made");
            field.text = text === undefined ? field.editText : text;
            field.rememberManualDraft();
            verify(field.draft !== null, "The typed text is a draft");
            return field;
        }

        function test_text_cell_hands_over_a_whole_number_once() {
            const cell = cellWithDraft("7");
            cell.commit();
            compare(committed.count, 1, "The cell hands the text over once");
            compare(committed.signalArguments[0][0], "7", "The cell hands over the typed text");
            compare(cell.refusal, "", "An accepted text gives no refusal");
            compare(cell.draft, null, "The draft ends");
            compare(cell.commitInProgress, null, "The commit ends");
            compare(cell.text, "5", "The cell shows its value again, which nothing has changed");
            cell.commit();
            compare(committed.count, 1, "Without a draft there is nothing to hand over");
        }
        function test_text_cell_left_unchanged_hands_over_nothing() {
            const cell = cellWithDraft("5");
            cell.commit();
            compare(committed.count, 0, "The shown text is no edit");
            compare(cell.refusal, "", "The shown text gives no refusal");
            compare(cell.draft, null, "The draft ends");
        }
        function test_text_cell_refuses_a_fraction() {
            const cell = cellWithDraft("5.5");
            cell.commit();
            compare(committed.count, 0, "A fraction is not handed over");
            compare(cell.refusal, "'5.5' is not a whole number", "The cell says why");
            compare(cell.draft, null, "The draft ends");
            compare(cell.text, "5", "The cell shows its value again");
        }
        function test_text_cell_keeps_the_draft_of_another_row() {
            const cell = cellWithDraft("7");
            cell.editIdentity = "another row";
            cell.commit();
            compare(committed.count, 0, "The text of another row is not handed over");
            compare(cell.refusal, "This draft belongs to a different row or project. Escape cancels it.", "The cell says why");
            verify(cell.draft !== null, "The draft stays until Escape");
            compare(cell.text, "7", "The typed text stays");
        }
        function test_locked_text_cell_does_nothing() {
            const cell = cellWithDraft("7");
            cell.locked = true;
            cell.commit();
            compare(committed.count, 0, "A locked cell hands nothing over");
            compare(cell.refusal, "", "A locked cell gives no refusal");
            verify(cell.draft !== null, "The draft stays");
        }
        function test_text_cell_keeps_a_draft_typed_during_its_commit() {
            const cell = cellWithDraft("7");
            const typeAgain = () => {
                cell.text = "9";
                cell.rememberManualDraft();
            };
            cell.committed.connect(typeAgain);
            cell.commit();
            cell.committed.disconnect(typeAgain);
            compare(committed.count, 1, "The first text is handed over once");
            verify(cell.draft !== null, "The newer draft stays");
            compare(cell.text, "9", "The newer text stays");
            compare(cell.commitInProgress, null, "The first commit ends");
            cell.commit();
            compare(committed.count, 2, "The newer draft has its own commit");
            compare(committed.signalArguments[1][0], "9", "The newer text is handed over");
        }

        function test_parameter_field_writes_a_number() {
            const field = fieldWithDraft("3.9");
            field.commit();
            compare(field.item.value, 3.9, "The parameter takes the typed number");
            compare(field.typedRefusal, "", "An accepted number gives no refusal");
            compare(field.draft, null, "The draft ends");
            compare(field.commitInProgress, null, "The commit ends");
            tryCompare(Session.project, "canUndo", true, 2000, "The edit can be undone");
        }
        function test_parameter_field_left_unchanged_writes_nothing() {
            const field = fieldWithDraft();
            field.commit();
            compare(field.item.value, 3.88, "The parameter keeps its number");
            compare(field.typedRefusal, "", "An unchanged number gives no refusal");
            compare(field.draft, null, "The draft ends");
            verify(!Session.project.canUndo, "Nothing was edited");
        }
        function test_parameter_field_refuses_a_word() {
            const field = fieldWithDraft("abc");
            field.commit();
            compare(field.item.value, 3.88, "The parameter keeps its number");
            compare(field.typedRefusal, "'abc' is not a number", "The field says why");
            compare(field.draft, null, "The draft ends");
            verify(!Session.project.canUndo, "Nothing was edited");
        }
        function test_parameter_field_keeps_the_draft_of_another_parameter() {
            const field = fieldWithDraft("3.9");
            const cell = Session.project.currentStructure.cell;
            const other = cell.angleAlpha.value;
            field.item = cell.angleAlpha;
            field.commit();
            compare(field.typedRefusal, "This draft no longer belongs to the displayed parameter. Escape cancels it.", "The field says why");
            verify(field.draft !== null, "The draft stays until Escape");
            compare(cell.lengthA.value, 3.88, "The first parameter keeps its number");
            compare(cell.angleAlpha.value, other, "The displayed parameter keeps its number");
            verify(!Session.project.canUndo, "Nothing was edited");
        }
    }
}
