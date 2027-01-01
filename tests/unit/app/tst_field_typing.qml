// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import "UiInteraction.js" as Ui
import "FileSpelling.js" as FileSpelling
import "SaveOutcome.js" as SaveOutcome

TestCase {
    id: test
    name: "FieldTyping"
    when: windowShown

    property var appWindow
    property int previousDelay
    property string previousLevel

    Component {
        id: application
        Main {
            width: 1400
            height: 1000
        }
    }
    SignalSpy {
        id: edits
        signalName: "edited"
    }
    SignalSpy {
        id: values
        signalName: "valueChanged"
    }

    function init() {
        previousLevel = Preferences.toolTipLevel;
        previousDelay = Preferences.toolTipDelay;
        Preferences.toolTipLevel = "All";
        Preferences.toolTipDelay = 100;
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The field typing witness uses the ordinary application window");
        appWindow.requestActivate();
        tryCompare(appWindow, "active", true, 2000, "Real key events belong to the active application window");
        const scratch = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project"));
        verify(Session.openProject(scratch), "The native app opens an independent scratch project: " + Session.lastError);
    }

    function cleanup() {
        edits.target = null;
        values.target = null;
        Session.closeProject();
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
        Preferences.toolTipLevel = previousLevel;
        Preferences.toolTipDelay = previousDelay;
    }

    function test_replaces_or_cancels_the_selected_value_data() {
        const controls = [
            {
                tag: "wavelength",
                page: "experiment",
                group: "instrument",
                control: "instrument.setup_wavelength",
                parameter: "hrpt.instrument.setup_wavelength",
                original: 1.494
            },
            {
                tag: "cell-length",
                page: "structure",
                group: "cell",
                control: "cell.length_a",
                parameter: "lbco.cell.length_a",
                original: 3.88
            },
            {
                tag: "atom-displacement",
                page: "structure",
                group: "atom_site_aniso",
                control: "atomSiteAdp.iso.0",
                parameter: "lbco.atom_site.La.adp_iso",
                original: 0.5
            },
            {
                tag: "analysis-value",
                page: "analysis",
                group: "parameters",
                table: "parameters.list",
                parameter: "lbco.cell.length_a",
                original: 3.88
            }
        ];
        const cases = [];
        for (const control of controls)
            for (const waitForAnimation of [false, true])
                cases.push(Object.assign({}, control, {
                    tag: control.tag + (waitForAnimation ? "-after-wait" : "-immediate"),
                    waitForAnimation
                }));
        return cases;
    }

    function findControl(data) {
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, appWindow, "group." + data.group);
        let name = data.control;
        if (data.table) {
            const table = Ui.find(Ui.page(appWindow), data.table, true);
            verify(table !== null, "Analysis exposes its actual parameter table");
            const index = Probe.rows(table.sourceModel).findIndex(row => row.parameter.fullName === data.parameter);
            verify(index >= 0, "The Analysis value belongs to the independently named parameter");
            table.positionViewAtIndex(index, ListView.Contain);
            table.forceLayout();
            name = "parameters.value." + index;
        }
        let control = null;
        tryVerify(() => {
            control = Ui.find(Ui.page(appWindow), name, true);
            return control !== null && control.enabled && control.item !== null;
        }, 2000, "The actual input or delegate is available: " + name);
        Ui.scrollIntoView(control);
        compare(control.item.fullName, data.parameter, "The clicked input belongs to the intended saved parameter");
        compare(control.item.value, data.original, "The loaded project has the independent starting value");
        return control;
    }

    function ownedVisibleTooltips(control) {
        return SettingsProof.tooltipObjects(control).filter(tip => TooltipClock.isTooltip(tip) && tip.visible && SettingsProof.tooltipOwnedBy(tip, control));
    }

    function openValue(control, click) {
        if (click) {
            const point = Ui.clickPoint(control);
            verify(point !== null, "The current value exposes a real mouse hit point");
            let pressDelay = 0;
            for (let parent = control.parent; parent; parent = parent.parent)
                if (typeof parent.pressDelay === "number")
                    pressDelay = Math.max(pressDelay, parent.pressDelay + 1);
            mouseClick(control, point.x, point.y, Qt.LeftButton, Qt.NoModifier, pressDelay);
        }
        let popup = null;
        tryVerify(() => {
            popup = findChild(control, Ui.parameterPopupName(control));
            return popup !== null && popup.visible;
        }, 2000, "Ordinary input makes this value's popup visible");
        return {
            popup,
            editor: Ui.parameterValue(test, control, popup)
        };
    }

    function typeDigits(text) {
        // SettingsProof.type selects all before sending its input. Send each ordinary key ourselves.
        for (const character of text)
            keyClick(character === "." ? Qt.Key_Period : Qt.Key_0 + Number(character), Qt.NoModifier, 0);
    }

    function verifySelected(input, token) {
        verify(input.editor.activeFocus, "The opened value editor already owns keyboard focus");
        compare(input.editor.text, token, "The popup offers the complete current edit token");
        compare(input.editor.selectedText, token, "The first click selects every digit of the current value");
    }

    function dismiss(input) {
        keyClick(Qt.Key_Escape, Qt.NoModifier, 0);
        tryCompare(input.popup, "visible", false, 2000, "Escape closes this popup");
    }

    function test_fixed_value_keeps_the_typed_zero_and_undo_restores_the_old_token() {
        const location = Session.projectDirectoryUrl(Session.project.path);
        const file = "experiments/hrpt.edi";
        const original = SettingsProof.text(location, file);
        const tag = "instrument.setup_wavelength";
        const authored = /^_instrument\.setup_wavelength 1\.494$/m;
        verify(authored.test(original), "The scratch project has the authored fixed wavelength");
        Session.closeProject();
        verify(SettingsProof.write(location, file, original.replace(authored, "_" + tag + " 0.5")),
               "The input copy gives the wavelength as exactly 0.5");
        verify(Session.openProject(location), "The real window reopens the authored input");
        const identity = "hrpt." + tag;
        const field = findControl({page: "experiment", group: "instrument", control: tag,
                                   parameter: identity, original: 0.5});
        verify(!field.item.free, "The wavelength is fixed before typing");
        verify(waitForPolish(appWindow), "The fixed field is laid out before the press");
        const input = openValue(field, true);
        verifySelected(input, "0.5");
        typeDigits("0.50");
        compare(input.editor.text, "0.50", "Physical typing puts the extra zero in the draft");
        keyClick(Qt.Key_Return, Qt.NoModifier, 0);
        tryCompare(field.item, "fileEditValue", "0.50", 2000,
                   "Return commits the typed spelling, even though its numerical value is unchanged");
        if (input.popup.visible)
            dismiss(input);
        verify(Session.project.canUndo, "Changing the spelling alone records a real edit");
        compare(field.item.value, 0.5, "The spelling edit keeps the numerical wavelength");
        compare(field.text, "0.5", "The fixed input at rest shows no zero at the end");

        const cell = findControl({page: "analysis", group: "parameters", table: "parameters.list",
                                  parameter: identity, original: 0.5});
        compare(cell.text, "0.5", "The Analysis value shows no zero at the end either");
        Ui.click(test, Probe, appWindow, "appBar.tab.experiment");
        Ui.click(test, Probe, appWindow, "sideBar.tab.text");
        let editor = null;
        tryVerify(() => {
            editor = Ui.find(Ui.page(appWindow), "text.view", true);
            return editor && Ui.rendered(editor) && editor.text.includes("_" + tag);
        }, 2000, "The real rendered Experiment Text tab presents its authored wavelength");
        compare(FileSpelling.parameter(editor.text, tag), "0.50",
                "The Text tab shows the exact same typed zero");
        SaveOutcome.verifySave(test, Session, () => Session.save(), "Save writes the typed token");
        compare(FileSpelling.parameter(SettingsProof.text(location, file), tag), "0.50",
                "The actual written file contains the typed zero");

        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        tryVerify(() => FileSpelling.parameter(editor.text, tag) === "0.5", 2000,
                  "Undo restores the original spelling in the Text tab");
        SaveOutcome.verifySave(test, Session, () => Session.save(), "Save writes the original token after Undo");
        compare(FileSpelling.parameter(SettingsProof.text(location, file), tag), "0.5",
                "The actual written file contains the original spelling after Undo");
    }

    function test_fitted_value_retyped_with_one_zero_uses_its_uncertainty_when_fixed() {
        Session.closeProject();
        const source = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project"));
        verify(Session.openProject(source), "The pinned LBCO example opens in a disposable copy");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => Session.project.fit.status !== "" && !Session.project.fit.running,
                  20000, "The real fit publishes a terminal result before the spelling edit");
        const dialog = findChild(appWindow, "fit.results");
        if (dialog && dialog.visible)
            dialog.close();
        Ui.click(test, Probe, appWindow, "appBar.tab.structure");
        const structure = Session.project.currentStructure;
        const length = structure.cell.lengthA;
        verify(length.free && length.uncertainty > 0,
               "The cell length really carries uncertainty from the completed LBCO fit");
        const field = findControl({page: "structure", group: "cell", control: "cell.length_a",
                                   parameter: "lbco.cell.length_a", original: length.value});
        const input = openValue(field, true);
        verify(input.editor.activeFocus && input.editor.selectedText === input.editor.text,
               "The fitted value editor selects its current token for replacement");
        const typed = String(length.value) + "0";
        compare(Number(typed), length.value, "The typed zero changes spelling without moving the fitted value");
        typeDigits(typed);
        compare(input.editor.text, typed, "The full fitted value and extra zero reach the actual editor");
        keyClick(Qt.Key_Return, Qt.NoModifier, 0);
        if (input.popup.visible)
            dismiss(input);
        verify(length.uncertainty > 0, "Retyping the same double preserves the fit uncertainty");

        findControl({page: "analysis", group: "parameters", table: "parameters.list",
                     parameter: "lbco.cell.length_a", original: length.value});
        const table = Ui.find(Ui.page(appWindow), "parameters.list", true);
        const row = Probe.rows(table.sourceModel).findIndex(entry =>
            entry.parameter.fullName === "lbco.cell.length_a");
        verify(row >= 0, "The named fitted cell length has an Analysis Free check box");
        const free = Ui.find(table, "parameters.free." + row, true);
        verify(free && free.checked, "The actual Free check box starts checked");
        Ui.scrollIntoView(free);
        Ui.clickDrawn(test, appWindow, free);
        tryCompare(length, "free", false, 2000, "The actual Free check box fixes the retyped fitted value");
        SaveOutcome.verifySave(test, Session, () => Session.save(), "The fixed fit result is saved");
        const text = SettingsProof.text(source, "structures/lbco.edi");
        compare(["a", "b", "c"].map(axis => FileSpelling.values(text, "_cell.length_" + axis)[0]),
                ["3.890790", "3.890790", "3.890790"],
                "The old uncertainty gives the final digits to the fixed value and its pure cubic copies");
    }

    function test_dragging_the_analysis_slider_keeps_the_same_six_digits_in_the_model_and_file() {
        const input = Session.projectDirectoryUrl(Session.project.path);
        const file = "experiments/hrpt.edi";
        const text = SettingsProof.text(input, file);
        const tag = "instrument.setup_wavelength";
        const pattern = /^_instrument\.setup_wavelength 1\.494$/m;
        verify(pattern.test(text), "The scratch input has the independently named fixed wavelength");
        Session.closeProject();
        verify(SettingsProof.write(input, file, text.replace(pattern, "_" + tag + " 12.9405601")),
               "The disposable input gives the fixed wavelength more than six significant digits");
        verify(Session.openProject(input), "The slider starts with the authored scratch model");
        const cell = findControl({page: "analysis", group: "parameters", table: "parameters.list",
                                  parameter: "hrpt." + tag, original: 12.9405601});
        cell.forceActiveFocus(Qt.TabFocusReason);
        const group = Ui.control(Probe, appWindow, "group.parameters");
        tryCompare(group, "selected", cell.item, 2000, "The slider is bound to the named fixed wavelength row");
        verify(!cell.item.free, "The slider adjusts a fixed parameter");
        const slider = Ui.control(Probe, appWindow, "parameters.slider");
        verify(slider && slider.enabled, "The real Analysis slider is available");
        Ui.scrollIntoView(slider);
        verify(Ui.exposed(slider), "The slider is reachable in the rendered window");
        const from = slider.leftPadding + slider.availableWidth * slider.visualPosition;
        const to = slider.leftPadding + slider.availableWidth * 0.62;
        mouseDrag(slider, from, slider.height / 2, to - from, 0);
        tryVerify(() => cell.item.value !== 12.9405601, 2000, "One real drag changes the model");
        const value = cell.item.value;
        verify(value >= slider.from && value <= slider.to, "The effective value lies within the slider bounds");
        const rounded = Number(slider.value.toPrecision(6));
        SaveOutcome.verifySave(test, Session, () => Session.save(), "The slider's effective value is saved");
        const written = Number(FileSpelling.parameter(SettingsProof.text(input, file), tag));
        const adopted = Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength").value;
        compare([value, written, adopted], [rounded, rounded, rounded],
                "The slider assigns six significant digits before Save and both the file and model keep them");
    }

    function test_replaces_or_cancels_the_selected_value(data) {
        const control = findControl(data);
        const item = control.item;
        edits.target = Session.project;
        values.target = item;
        edits.clear();
        values.clear();
        verify(!Session.project.canUndo, "The independently opened project starts without an Undo entry");

        verify(waitForPolish(appWindow), "The selected value's viewport settles before real hover");
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "The selected control reaches a rendered frame before hover");
        verify(TooltipClock.movePointer(appWindow.contentItem, 10, appWindow.height / 2), "Hover begins away from the target value");
        tryVerify(() => {
            if (!control.hovered) {
                const target = Ui.clickPoint(control);
                if (target !== null)
                    TooltipClock.movePointer(control, target.x, target.y);
            }
            return ownedVisibleTooltips(control).some(tip => tip.opened && tip.text !== "");
        }, 3000, "Before clicking, real hover opens a tooltip owned by the original value");

        let input = openValue(control, true);
        if (data.waitForAnimation) {
            tryCompare(input.popup, "opened", true, 2000, "The delayed input starts after the popup animation");
            wait(350);
        }
        verifySelected(input, item.fileEditValue);
        typeDigits("1.54822");
        compare(input.editor.text, "1.54822", "Ordinary digits replace the previous value in full");
        tryCompare(input.popup, "opened", true, 2000, "The popup opens fully without disturbing the draft typed during entry");
        verify(!ownedVisibleTooltips(control).some(tip => tip.opened), "Opening the value popup dismisses the original fully open tooltip");
        tryVerify(() => input.popup.opened && ownedVisibleTooltips(control).length === 0, 1500, "The tooltip fades out completely while the value popup stays open");
        compare(input.editor.text, "1.54822", "Finishing the popup animation preserves the first draft");
        compare(item.value, data.original, "Typing a draft does not edit the model before Return");
        compare(edits.count, 0, "The first draft opens no project edit");
        keyClick(Qt.Key_Return, Qt.NoModifier, 0);
        tryCompare(item, "value", 1.54822, 2000, "Return commits only the replacement number");
        if (input.popup.visible)
            dismiss(input);
        compare(values.count, 1, "Return and popup focus loss deliver one value change");
        compare(edits.count, 1, "Return and popup focus loss publish exactly one project edit");

        input = openValue(control, true);
        tryCompare(input.popup, "opened", true, 2000, "The reopened popup settles before a second pointer click");
        verifySelected(input, item.fileEditValue);
        const start = input.editor.positionToRectangle(0);
        mouseClick(input.editor, start.x, start.y + start.height / 2);
        compare(input.editor.selectedText, "", "A click inside the already opened editor clears its opening selection");
        compare(input.editor.cursorPosition, 0, "The second pointer click puts the caret at the chosen character");
        keyClick(Qt.Key_A, Qt.ControlModifier, 0);
        compare(input.editor.selectedText, input.editor.text, "Ctrl+A still selects the whole value after placing the caret");
        typeDigits("1.64822");
        compare(input.editor.text, "1.64822", "The escape witness has a valid replacement draft");
        dismiss(input);
        compare(item.value, 1.54822, "Escape discards the new draft and keeps the previously committed value");
        compare(edits.count, 1, "Escape adds no project edit");

        const previous = control.nextItemInFocusChain(false);
        verify(previous !== null && previous !== control, "The value has a real predecessor in the app's focus chain");
        previous.forceActiveFocus();
        verify(previous.activeFocus, "Tab starts on the preceding control");
        keyClick(Qt.Key_Tab, Qt.NoModifier, 0);
        tryCompare(control, "activeFocus", true, 2000, "Tab reaches the original value without a mouse click");
        if (control.opensPopup === true) {
            compare(control.selectedText, control.text, "Tab to a standalone field selects its whole value");
        } else {
            keyClick(Qt.Key_Return, Qt.NoModifier, 0);
            input = openValue(control, false);
            verifySelected(input, item.fileEditValue);
            tryCompare(input.popup, "opened", true, 2000, "The keyboard-opened popup settles before Escape");
            dismiss(input);
        }
        compare(values.count, 1, "Caret movement, Tab and cancelled edits leave the first value change alone");
        compare(edits.count, 1, "Keyboard inspection adds no duplicate edit");
        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        tryCompare(item, "value", data.original, 2000, "One ordinary Undo restores the independent original value");
        compare(Session.project.canUndo, false, "Exactly one Undo entry was recorded for Return");
    }
}
