// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ProjectEditCommit"
    when: windowShown
    property var appWindow
    property var page
    property url projectUrl
    Component {
        id: mainFactory
        Main {}
    }
    Component {
        id: descriptionFactory
        DescriptionTab {}
    }
    function init() {
        projectUrl = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        verify(String(projectUrl) !== "" && Session.openProject(projectUrl), "Project edit cases open their own valid saved project");
        tryCompare(Session.project, "calculating", false, 10000, "The project finishes loading before metadata input");
        appWindow = mainFactory.createObject(null, {
            width: 1100,
            height: 800
        });
        verify(appWindow !== null, "The actual Main supplies the Save button and modified window title");
        page = descriptionFactory.createObject(appWindow.contentItem, {
            project: Session.project,
            x: 20,
            y: 70,
            width: 1050,
            height: 680,
            z: 100
        });
        verify(page !== null && waitForPolish(page), "The actual Project description pane lays out its editable fields");
        verify(waitForRendering(appWindow.contentItem), "The actual app window renders before pointer input");
        compare(Session.project.modified, false, "Each focus-leave witness starts from an unmodified saved project");
    }
    function cleanup() {
        if (page)
            page.destroy();
        if (appWindow)
            appWindow.destroy();
        page = null;
        appWindow = null;
        Session.closeProject();
    }
    function test_metadata_commits_on_every_focus_leave_data() {
        const rows = [];
        for (const field of ["name", "title", "description"])
            for (const leave of ["tab", "return", "field", "page"])
                rows.push({
                    tag: field + "-" + leave,
                    field: field,
                    leave: leave
                });
        return rows;
    }
    function test_metadata_commits_on_every_focus_leave(data) {
        const field = findChild(page, "project." + data.field);
        verify(field !== null, "The test reaches the actual named Project metadata field");
        mouseClick(field, field.width / 2, field.height / 2);
        tryCompare(field, "activeFocus", true, 1000, "Real pointer input focuses the metadata editor");
        const multiline = data.field === "description" && data.leave === "return";
        const entered = multiline ? "Focusdescription" : data.field === "name" ? "focus_name" : "Focus " + data.field;
        const wanted = multiline ? "Focus\ndescription" : entered;
        verify(SettingsProof.type(field, entered), "Actual window key events replace the focused metadata text");
        if (multiline) {
            verify(SettingsProof.key(field, Qt.Key_Home), "Home moves to the start of the description line");
            for (const letter of "Focus")
                verify(SettingsProof.key(field, Qt.Key_Right), "Right moves through the first word: " + letter);
            verify(SettingsProof.key(field, Qt.Key_Return), "Return goes through the multiline editor");
            verify(field.activeFocus, "Return keeps the description editor active");
            compare(field.text, wanted, "Return inserts a line break without losing either part of the description");
            compare(Session.project.modified, false, "The multiline draft has not committed while the editor has focus");
            verify(SettingsProof.key(field, Qt.Key_Tab), "Tab leaves the multiline editor and commits its draft");
        } else if (data.leave === "tab")
            verify(SettingsProof.key(field, Qt.Key_Tab), "Tab goes through the actual app window's focus navigation");
        else if (data.leave === "return")
            verify(SettingsProof.key(field, Qt.Key_Return), "Return goes through the actual editor's accepted handler");
        else if (data.leave === "field") {
            const other = findChild(page, "project." + (data.field === "title" ? "description" : "title"));
            verify(other !== null, "The other-field witness is another real metadata editor");
            mouseClick(other, other.width / 2, other.height / 2);
        } else
            mouseClick(page, page.width - 15, page.height - 15);
        tryCompare(Session.project, "modified", true, 1000, "Leaving a metadata edit by Tab, Return, another field or the page commits and modifies the project");
        compare(Session.project[data.field], wanted, "The committed model holds exactly the user's new metadata text");
        const save = findChild(appWindow, "appBar.button.save");
        verify(save !== null && save.enabled, "Every committed metadata edit enables the actual Save control");
        verify(appWindow.title.startsWith("• "), "A committed metadata edit marks the real app window title");
        mouseMove(page, page.width - 15, page.height - 15);
        if (!field.activeFocus) {
            tryCompare(field.font, "bold", false, 1000, "A metadata field drops the focused bold look when active focus leaves");
        }
        mouseClick(save, save.width / 2, save.height / 2);
        tryCompare(Session.project, "modified", false, 1000, "The real Save button writes and clears the modified state");
        const text = SettingsProof.text(projectUrl, "project.edi");
        const match = multiline
            ? text.match(/^_metadata\.description[ \t]*\n;\n([^]*?)\n;[ \t]*$/m)
            : text.match(new RegExp("^_metadata\\." + data.field + "[ \\t]+(.*)$", "m"));
        verify(match !== null, "A save contains the edited metadata item in project.edi");
        if (multiline) {
            compare(match[1], "Focus\n\ndescription", "A blank file line preserves the authored paragraph break");
            Session.closeProject();
            verify(Session.openProject(projectUrl), "The saved multiline description reopens");
            compare(Session.project.description, wanted, "The reopened model retains the exact multiline edit");
        } else {
            const value = match[1].trim().replace(/^(['"])(.*)\1$/, "$2");
            compare(value, wanted, "The saved metadata item contains the new user text rather than the old field value");
        }
    }

    function test_app_bar_save_applies_text_and_refuses_a_bad_edit() {
        page.visible = false;
        Ui.click(test, Probe, appWindow, "appBar.tab.structure");
        Ui.waitForWorkflowPage(test, appWindow);
        Ui.selectSidebarTab(test, Ui.page(appWindow).item, "text");
        let editor;
        tryVerify(() => {
            editor = Ui.control(Probe, appWindow, "text.view");
            return editor && !editor.readOnly;
        }, 5000, "The Structure Text tab exposes the editable project block");
        const structure = Session.project.currentStructure;
        const structureFile = "structures/phase.edi";
        const newValue = 5.4317;
        const lengthItem = /(^_cell\.length_a[ \t]+)\S+/m;
        const edited = editor.text.replace(lengthItem, (_, tag) => tag + newValue);
        verify(edited !== editor.text, "The accepted edit changes the independently selected cell length");
        editor.text = edited;
        Ui.click(test, Probe, appWindow, "appBar.button.save");
        tryCompare(structure.cell.lengthA, "value", newValue, 5000, "App-bar Save applies the changed Text tab to the model");
        tryCompare(Session.project, "modified", false, 5000, "App-bar Save finishes writing the edited project");
        const written = SettingsProof.fileObservation(projectUrl, structureFile);
        verify(written.exists, "App-bar Save leaves the edited structure document on disk");
        verify(/^data_phase[ \t]*$/m.test(written.text), "The saved file contains the edited Structure data block");
        const savedLength = written.text.match(/^_cell\.length_a[ \t]+(\S+)/m);
        verify(savedLength !== null, "The edited structure document contains its saved cell length");
        compare(Number(savedLength[1].replace(/\([^()]+\)$/, "")), newValue, "The edited cell length is written to the structure document");

        const accepted = editor.text;
        const atomLines = accepted.split("\n");
        const firstAtom = atomLines.findIndex(line => /^A\s+La\s/.test(line));
        const secondAtom = atomLines.findIndex(line => /^B\s+La\s/.test(line));
        verify(firstAtom >= 0 && secondAtom > firstAtom, "The Structure Text tab has both authored atom rows");
        const loop = atomLines.lastIndexOf("loop_", firstAtom);
        const headers = atomLines.slice(loop + 1, firstAtom).map(line => line.trim()).filter(line => /^_atom_site\./.test(line));
        const coordinate = headers.indexOf("_atom_site.fract_x");
        verify(loop >= 0 && coordinate > 0, "The authored numeric cell has its own atom-loop column");
        const corruptCoordinate = line => line.trim().split(/\s+/).map((token, column) =>
            column === coordinate ? "invalid_coordinate" : token).join(" ");
        const equalErrors = [...atomLines];
        equalErrors[firstAtom] = corruptCoordinate(atomLines[firstAtom]);
        equalErrors[secondAtom] = corruptCoordinate(atomLines[secondAtom]);
        const secondError = [...equalErrors];
        secondError[firstAtom] = atomLines[firstAtom];
        const addedRow = [...atomLines];
        const addedCells = corruptCoordinate(atomLines[secondAtom]).split(" ");
        addedCells[0] = "C";
        addedRow.splice(secondAtom + 1, 0, addedCells.slice(0, coordinate).join(" "), addedCells.slice(coordinate).join(" "));
        const refusals = [
            {
                draft: accepted + "\n_cel1.length_a 'unclosed_structure_value\n",
                marker: "unclosed_structure_value",
                reason: /unterminated.*quoted/i
            },
            {
                draft: accepted.replace(lengthItem, "$1not_a_number"),
                marker: "not_a_number",
                reason: /invalid number.*not_a_number/i
            },
            {
                draft: equalErrors.join("\n"),
                marker: "invalid_coordinate",
                reason: /invalid number.*invalid_coordinate/i,
                exactLine: firstAtom + 1
            },
            {
                draft: secondError.join("\n"),
                marker: "invalid_coordinate",
                reason: /invalid number.*invalid_coordinate/i,
                exactLine: secondAtom + 1
            },
            {
                draft: addedRow.join("\n"),
                marker: "invalid_coordinate",
                reason: /invalid number.*invalid_coordinate/i,
                exactLine: secondAtom + 3
            }
        ];
        for (const {
            draft,
            marker,
            reason,
            exactLine
        } of refusals) {
            const line = exactLine ?? (1 + draft.split("\n").findIndex(value => value.includes(marker)));
            verify(line > 0 && draft.split("\n")[line - 1].includes(marker), "The expected line contains the authored bad value: " + marker);
            editor.text = draft;
            Ui.click(test, Probe, appWindow, "appBar.button.save");
            let refusal;
            tryVerify(() => {
                refusal = Probe.rows(Session.loadWarnings).find(row => row.severity === "error" && row.message.includes(structureFile) && reason.test(row.message));
                return !!refusal;
            }, 5000, "Messages explains why Save refused the structure edit: " + marker);
            compare(editor.text, draft, "The refused edit remains available for correction: " + marker);
            compare(structure.cell.lengthA.value, newValue, "Refusing invalid text preserves the last applied value: " + marker);
            const afterRefusal = SettingsProof.fileObservation(projectUrl, structureFile);
            compare(afterRefusal.base64, written.base64, "Refusing invalid text leaves the edited structure bytes intact: " + marker);
            const reportedLine = new RegExp("\\bline\\s+" + line + "\\b", "i");
            verify(reportedLine.test(refusal.message), "Messages names edited line " + line + ": " + refusal.message);
            editor.text = accepted;
            tryVerify(() => !Probe.rows(Session.loadWarnings).some(row => row.severity === "error" && row.message.includes(structureFile)), 5000, "Restoring the accepted text clears its refusal before the next edit");
        }
    }
}
