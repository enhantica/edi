// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "RowWindowOwnership"
    when: windowShown

    property var app
    property var project
    property url folder
    readonly property string phaseFile: "structures/phase.edi"
    readonly property var banks: ["experiments/alpha.edi", "experiments/beta.edi"]
    readonly property url resolutionFile: Qt.resolvedUrl("../../fixtures/instrument_banks/four_banks.irf")
    readonly property var authored: [
        ["Left", "Si", 0.11, 0.22, 0.33],
        ["Middle", "O", 0.25, 0.34, 0.43],
        ["Right", "Na", 0.37, 0.46, 0.55]
    ]

    Component { id: windowFactory; Main {} }

    function init() {
        folder = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/row_window_ownership"));
        app = windowFactory.createObject(null, {width: 1400, height: 900, visible: true});
        verify(app !== null, "The ownership checks use a real application window");
        app.requestActivate();
        tryCompare(app, "active", true, 2500, "The application can receive the eventual confirmation key");
        verify(Session.openProject(folder), "The authored atom and instrument project opens: " + Session.lastError);
        project = Session.project;
        settle();
    }

    function cleanup() {
        project = null;
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
    }

    function settle() {
        tryVerify(() => !project.calculating, 15000, "The published model has settled before its state is read");
    }

    function page(tab, group) {
        Ui.click(test, Probe, app, "appBar.tab." + tab);
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, app, group);
    }

    function press(item, description) {
        Ui.scrollIntoView(item);
        let point;
        tryVerify(() => item && item.visible && item.enabled && (point = Ui.clickPoint(item)),
                  2500, "The requested confirmation can be clicked: " + description);
        mouseClick(item, point.x, point.y);
    }

    function popup(name) {
        let opened;
        tryVerify(() => {
            opened = Probe.objectsNamed(app, name).concat(Probe.objectsNamed(app.contentItem, name),
                Ui.itemsWithProperty(app.contentItem, "owner").map(item => item.owner))
                .find(item => item && item.objectName === name && item.opened);
            return !!opened;
        }, 3000, "The real window opens from its row: " + name);
        return opened;
    }

    function saved(files) {
        Ui.saveProject(test, Session, "The ordinary Save command writes complete project files");
        return files.map(name => {
            const observation = SettingsProof.fileObservation(folder, name);
            verify(observation.exists && observation.text.length > 0, "Save includes the entire file: " + name);
            return observation.text;
        });
    }

    function atomRows() {
        return Probe.rows(project.currentStructure.atomSites).map(row => [
            row.label, row.typeSymbol, row.fractX.value, row.fractY.value, row.fractZ.value
        ]);
    }

    function atomPicker(index) {
        return Ui.openAtomType(test, app, Ui.control(Probe, app, "atomSite.typeSymbol." + index));
    }

    function typeIron(dialog) {
        const field = findChild(dialog.contentItem, "atomType.search");
        verify(field && field.visible, "The live picker displays its keyboard search field");
        press(field, "Atom type search");
        tryCompare(field, "activeFocus", true, 2500, "Pointer focus reaches the real picker search");
        verify(SettingsProof.type(field, "Fe"), "Physical keyboard events reach the picker");
        tryCompare(field, "text", "Fe", 2500, "The requested element is fully typed before confirmation");
    }

    function labels(left, right) {
        const sites = project.currentStructure.atomSites;
        verify(sites.setText(0, "label", "Temporary"), "A spare identifier releases the left atom's label");
        verify(sites.setText(2, "label", right), "The right atom is renamed without an object replacement");
        verify(sites.setText(0, "label", left), "The former right label now belongs to the left atom");
    }

    function test_live_atom_follows_its_position_and_only_its_type_changes_data() {
        return ["remove-neighbour", "move-neighbour", "rename-neighbour", "exchange-labels"].map(tag => ({tag}));
    }

    function test_live_atom_follows_its_position_and_only_its_type_changes(data) {
        page("structure", "group.atom_site");
        compare(atomRows(), authored, "The three authored sites identify the owner independently of its label");
        const dialog = atomPicker(2);
        typeIron(dialog);
        const sites = project.currentStructure.atomSites;
        const expected = authored.map(row => row.slice());
        if (data.tag === "remove-neighbour") {
            compare(sites.remove(0), "", "Removing the earlier neighbour shifts the owner's table row");
            expected.shift();
        } else if (data.tag === "move-neighbour") {
            sites.item(0, "fractX").value = 0.19;
            expected[0][2] = 0.19;
        } else if (data.tag === "rename-neighbour") {
            verify(sites.setText(0, "label", "MovedName"), "The neighbouring site takes a new label");
            expected[0][0] = "MovedName";
        } else {
            labels("Right", "Left");
            expected[0][0] = "Right";
            expected[2][0] = "Left";
        }
        settle();
        compare(atomRows(), expected, "The intervening action leaves the independently expected labels, types, and positions");
        const [before] = saved([phaseFile]);
        verify(dialog.opened, "Changing another site keeps the owner's picker open");
        const owner = expected[expected.length - 1];
        const onlyType = new RegExp("^(" + owner[0] + "[ \\t]+)Na(?=[ \\t])", "m");
        verify(onlyType.test(before), "The complete saved file still gives sodium to the original owner");
        keyClick(Qt.Key_Return);
        tryCompare(dialog, "visible", false, 2500, "Enter confirms the live owner's type and closes its picker");
        owner[1] = "Fe";
        settle();
        const [after] = saved([phaseFile]);
        compare(atomRows(), expected, "The original object takes iron and every other type and position stays exact");
        compare(after, before.replace(onlyType, "$1Fe"),
                "The user's Save changes exactly the owner's type token in the whole structure file");
    }

    function test_retired_atom_closes_and_keyboard_reaches_the_next_owner_data() {
        return ["remove-owner", "undo-label-exchange", "redo-label-exchange"].map(tag => ({tag}));
    }

    function test_retired_atom_closes_and_keyboard_reaches_the_next_owner(data) {
        page("structure", "group.atom_site");
        const expected = authored.map(row => row.slice());
        if (data.tag !== "remove-owner") {
            labels("Right", "Left");
            expected[0][0] = "Right";
            expected[2][0] = "Left";
            if (data.tag === "redo-label-exchange") {
                project.undo();
                expected[0][0] = "Temporary";
            }
        }
        settle();
        compare(atomRows(), expected, "The dialog starts from independently identified current sites");
        const dialog = atomPicker(2);
        typeIron(dialog);
        if (data.tag === "remove-owner") {
            compare(project.currentStructure.atomSites.remove(2), "", "Remove retires the exact site's row");
            expected.pop();
        } else if (data.tag === "undo-label-exchange") {
            project.undo();
            expected[0][0] = "Temporary";
        } else {
            project.redo();
            expected[0][0] = "Right";
        }
        settle();
        compare(atomRows(), expected, "Retirement leaves the expected authored rows with their original types and coordinates");
        const [before] = saved([phaseFile]);
        const closed = !dialog.opened;
        if (!closed)
            keyClick(Qt.Key_Return);
        settle();
        const [after] = saved([phaseFile]);
        compare(atomRows(), expected, "A retired picker cannot change either a surviving or a recreated atom");
        compare(after, before, "A retired picker writes no byte to the complete structure file");
        verify(closed, "The retired picker closes itself before a confirmation can be delivered");
        tryCompare(dialog, "visible", false, 2500, "The retired popup releases its keyboard surface");
        const next = atomPicker(0);
        typeIron(next);
        keyClick(Qt.Key_Return);
        tryCompare(next, "visible", false, 2500, "The keyboard confirms the next owner's live picker normally");
        expected[0][1] = "Fe";
        settle();
        compare(atomRows(), expected, "The next real choice reaches only its intended site after automatic closure");
    }

    function structureQuestion(index) {
        const name = "structures.structure." + index;
        const chip = Ui.control(Probe, app, name);
        press(chip, "Structure type of the selected row");
        const menu = findChild(chip, name + ".menu");
        verify(menu, "The Structure menu belongs to the actual clicked cell");
        tryCompare(menu, "opened", true, 2500, "The Structure menu finishes opening");
        const option = Array.from({length: menu.count}, (_, i) => menu.itemAt(i))
            .find(item => item && item.objectName === name + ".option.magnetic");
        press(option, "Magnetic");
        return popup("structures.typeDialog.confirm");
    }

    function instrumentChooser(group) {
        const cell = Ui.control(Probe, app, "experiments.loadInstrument." + group);
        verify(cell && cell.visible, "The requested experiment has an empty Instrument file cell");
        const load = Ui.itemsWithProperty(cell, "clicked").find(item => item !== cell && item.text === "Load");
        press(load, "Load in the requested Instrument file cell");
        const menu = popup("experiments.instrumentMenu");
        const option = Array.from({length: menu.count}, (_, i) => menu.itemAt(i))
            .find(item => item && item.objectName === "experiments.instrumentFile");
        press(option, "Choose an instrument file");
        let chooser;
        tryVerify(() => {
            chooser = SettingsProof.projectFileDialogs(app, false)[0];
            return chooser && chooser.visible;
        }, 4000, "The native file chooser opens for the instrument row");
        return chooser;
    }

    function rowWindow(tag, row) {
        if (tag === "structure-type" || tag === "magnetic-structure") {
            const question = structureQuestion(row);
            if (tag === "structure-type")
                return question;
            press(question.standardButton(Dialog.Ok), "Open magnetic candidate selection");
            return popup("structures.magneticPopup");
        }
        const group = project.currentExperimentGroup;
        if (tag === "experiment-type")
            return Ui.openExperimentType(test, Probe, app, group);
        const chooser = instrumentChooser(group);
        if (tag === "instrument-file")
            return chooser;
        verify(SettingsProof.chooseProjectLocation(chooser, resolutionFile, false),
               "The native chooser accepts the authored four-bank instrument file");
        const dialog = popup("instrumentBanks");
        const button = dialog.standardButton(Dialog.Ok);
        tryCompare(button, "enabled", true, 2500, "The input file produces a real bank assignment the user could confirm");
        return dialog;
    }

    function deliverConfirmation(dialog, tag) {
        if (tag === "instrument-file") {
            verify(SettingsProof.chooseProjectLocation(dialog, resolutionFile, false),
                   "An instrument choice is delivered through the original native chooser");
        } else if (tag === "magnetic-structure") {
            const add = Ui.dialogButton(dialog, "magnetic.add");
            if (add && add.enabled)
                press(add, "Add magnetic structure");
        } else {
            const button = tag === "experiment-type" ? Ui.dialogButton(dialog, "experiments.typeDialog.ok")
                                                     : dialog.standardButton(Dialog.Ok);
            press(button, "OK in the original window");
        }
    }

    function test_recreated_row_never_receives_the_old_windows_confirmation_data() {
        return ["structure-type", "magnetic-structure", "experiment-type", "instrument-file",
                "instrument-banks"].map(tag => ({tag}));
    }

    function test_recreated_row_never_receives_the_old_windows_confirmation(data) {
        const structure = data.tag === "structure-type" || data.tag === "magnetic-structure";
        const count = structure ? project.structures.count : project.experiments.count;
        if (structure) {
            project.currentStructureIndex = 0;
            verify(project.duplicateStructure(), "The project makes a second, independent structure to own the window");
        } else {
            project.currentExperimentIndex = 0;
            verify(project.duplicateExperiment(), "The project makes a second, independent instrument to own the window");
        }
        settle();
        page(structure ? "structure" : "experiment", structure ? "group.structures" : "group.experiments");
        const owner = structure ? project.currentStructure : project.currentExperiment;
        const name = owner.name;
        verify(name !== (structure ? "phase" : "alpha"), "The duplicate has its own authored block name");
        const ownerFile = (structure ? "structures/" : "experiments/") + name + ".edi";
        const files = (structure ? [phaseFile] : banks).concat([ownerFile]);
        const before = saved(files);
        const dialog = rowWindow(data.tag, project.currentStructureIndex);

        project.undo();
        settle();
        compare(structure ? project.structures.count : project.experiments.count, count,
                "Undo removes the exact object that owned the open window");
        const closed = data.tag === "instrument-file" ? !dialog.visible : !dialog.opened;
        project.redo();
        settle();
        compare(structure ? project.structures.count : project.experiments.count, count + 1,
                "Redo recreates an object at the same place");
        const table = structure ? project.structures : project.experiments;
        const replacement = Probe.rows(table).findIndex(row => row.name === name);
        verify(replacement >= 0, "The replacement carries the same displayed name as the retired owner");
        if (structure)
            project.currentStructureIndex = replacement;
        else
            project.currentExperimentIndex = replacement;
        const reopened = data.tag === "instrument-file" ? dialog.visible : dialog.opened;
        if (reopened)
            deliverConfirmation(dialog, data.tag);
        else if (data.tag === "structure-type" || data.tag === "instrument-banks")
            dialog.accepted(); // Deliver the queued acceptance after the owner has been recreated.
        settle();
        compare(structure ? project.structures.count : project.experiments.count, count + 1,
                "An obsolete confirmation creates or removes no object");
        compare(saved(files), before,
                "The recreated owner and every neighbouring block save byte for byte as before the window opened");
        verify(closed && !reopened, "The window closes when its owner goes and stays closed when its name returns");
    }

    function test_background_question_cannot_write_after_bank_switch() {
        project.currentExperimentIndex = 0;
        page("experiment", "group.background");
        const before = saved(banks);
        const selector = Ui.control(Probe, app, "background.type");
        verify(selector && selector.options.isEnabled("polynomial"), "The visible background selector offers Polynomial");
        compare(selector.token, "line-segment", "The background question starts with two authored line segments");
        const group = Ui.control(Probe, app, "background.rows");
        const dialog = findChild(group, "background.typeQuestion");
        verify(dialog !== null, "The Background group owns its type confirmation");
        compare(project.currentExperiment.background.count, 2, "Two authored points require an explicit confirmation");
        const index = selector.options.indexOf("polynomial");
        selector.activated(index);
        tryCompare(dialog, "opened", true, 2500, "Choosing Polynomial opens the actual background confirmation");
        project.currentExperimentIndex = 1;
        tryCompare(project.currentExperiment, "name", "beta", 2500, "The second bank becomes visible while the old question is up");
        const closed = !dialog.opened;
        if (!closed)
            press(dialog.standardButton(Dialog.Ok), "OK in the old background question");
        else
            dialog.accepted(); // A press queued before closing still belongs to the old question.
        settle();
        compare(project.currentExperiment.backgroundType, "line-segment", "The bank now shown retains its original line segments");
        project.currentExperimentIndex = 0;
        tryCompare(project.currentExperiment, "name", "alpha", 2500, "The original bank is visible again");
        compare(project.currentExperiment.backgroundType, "line-segment", "The original bank retains its original line segments too");
        compare(saved(banks), before, "The stale question changes no byte of either complete experiment file");
        verify(closed && !dialog.opened, "Changing bank dismisses the original question for good");
    }

    function chooseExperimentType(dialog, axis, token) {
        const field = Ui.experimentTypeField(test, dialog, axis);
        const index = field.options.indexOf(token);
        verify(field.enabled && field.options.isEnabled(token) && index >= 0,
               "The held experiment offers the requested editable choice: " + token);
        press(field, "Experiment Type selector for " + axis);
        tryCompare(field.popup, "opened", true, 2500, "The actual type option list opens");
        const list = field.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        let option;
        tryVerify(() => (option = list.itemAtIndex(index)) && option.enabled && Ui.clickPoint(option),
                  2500, "The intended type option is drawn in the list: " + token);
        const point = Ui.pointerAfterFrame(test, app, option);
        const inWindow = option.mapToItem(app.contentItem, point.x, point.y);
        mouseClick(app.contentItem, inWindow.x, inWindow.y);
        tryVerify(() => dialog.opened && Ui.experimentTypeField(test, dialog, axis).token === token,
                  2500, "The same type dialog shows the just-chosen value for its held experiment: " + token);
    }

    function test_experiment_type_shows_its_owner_through_two_choices() {
        verify(project.createExperiment(), "A simulation supplies an independently editable experiment");
        const ownerIndex = project.currentExperimentIndex;
        const ownerName = project.currentExperiment.name;
        verify(project.createExperiment(), "The page can show a different simulation from the modal's owner");
        const otherIndex = project.currentExperimentIndex;
        const otherName = project.currentExperiment.name;
        verify(ownerName !== otherName, "The editable simulations have different saved names");
        page("experiment", "group.experiments");
        const files = ["experiments/" + ownerName + ".edi", "experiments/" + otherName + ".edi"];
        const before = saved(files);
        project.currentExperimentIndex = ownerIndex;
        const dialog = Ui.openExperimentType(test, Probe, app, project.currentExperimentGroup);
        compare(Ui.experimentTypeField(test, dialog, "beamMode").token, "constant wavelength",
                "The owner's simulation initially shows constant wavelength");

        const experimentPage = Ui.page(app).item;
        verify(experimentPage !== null, "The visible Experiment page has finished loading");
        project.currentExperimentIndex = otherIndex;
        tryVerify(() => experimentPage.experiment?.name === otherName, 2500,
                  "Another experiment is shown behind the still-open type dialog");
        chooseExperimentType(dialog, "beamMode", "time-of-flight");
        settle();
        verify(dialog.opened, "The same dialog remains open after replacing the owner's type data");
        project.currentExperimentIndex = otherIndex;
        tryVerify(() => experimentPage.experiment?.name === otherName, 2500,
                  "The other experiment remains on screen for the second click");
        chooseExperimentType(dialog, "sampleForm", "single crystal");
        settle();
        press(Ui.dialogButton(dialog, "experiments.typeDialog.ok"), "OK in the original Experiment Type dialog");
        tryCompare(dialog, "visible", false, 2500, "OK closes the same dialog after both real choices");
        const after = saved(files);
        verify(/^_experiment_type\.sample_form\s+["']single crystal["']/m.test(after[0]),
               "The owner's complete file saves its second authored choice");
        compare(after[1], before[1], "The experiment shown during both choices saves exactly its original file");
    }
}
