// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

// Create experiment in a project that holds a structure and no experiment, for each sample form and beam mode, without
// a file and with one loaded from the dialog.
CreateLoadQuestionsSession {
    id: test
    name: "CreateEveryTypeSession"

    // Which types have a pattern before any data are loaded. A time-of-flight single crystal has none: each of its
    // reflections has a wavelength of its own, which only the measured file gives (edi ADR-0049).
    readonly property var types: ({
        "powder-cwl": {form: "powder", beam: "constant wavelength", simulates: true, file: "values.xye", points: 3},
        "powder-tof": {form: "powder", beam: "time-of-flight", simulates: true, file: "uncalibrated.gsa", points: 0},
        "crystal-cwl": {form: "single crystal", beam: "constant wavelength", simulates: true, file: "crystal-cwl.dat", points: 3},
        "crystal-tof": {form: "single crystal", beam: "time-of-flight", simulates: false, file: "crystal-tof.dat", points: 3}
    })

    readonly property var fieldItems: ({
        "Wavelength": "setup_wavelength", "Wavelength 1": "setup_wavelength",
        "Wavelength 2": "setup_wavelength_2", "Intensity ratio 2/1": "setup_wavelength_2_to_1_ratio",
        "TOF offset": "calib_d_to_tof_offset", "TOF linear": "calib_d_to_tof_linear",
        "TOF quadratic": "calib_d_to_tof_quadratic"
    })
    // What a user types into the fields of Create experiment before a file that states no value of its own.
    readonly property var typedValues: ({
        "powder-cwl": [["Wavelength", "1.5473"]],
        "powder-tof": [["TOF offset", "37.25"], ["TOF linear", "16000.5"], ["TOF quadratic", "0.125"]],
        "crystal-cwl": [["Wavelength", "1.5473"]],
        "crystal-tof": []
    })

    function check_create_type_data() {
        const cases = [];
        for (const type of Object.keys(types))
            for (const route of ["button", "file", "joint"])
                cases.push({tag: type + "-" + route, type, route});
        return cases;
    }

    function chooseToken(dialog, axis, token) {
        const box = Ui.experimentTypeField(test, dialog, axis);
        if (box.token === token)
            return;
        verify(box.enabled, "The type can be chosen before any file is loaded: " + axis);
        click(box);
        waitForPopup(box.popup, "opened", true, "The selector opens its choices: " + axis);
        const list = box.popup.contentItem;
        const index = box.options.indexOf(token);
        verify(index >= 0, "The selector offers the choice " + token);
        list.positionViewAtIndex(index, ListView.Contain);
        tryVerify(() => { settle(); return list.itemAtIndex(index)?.enabled === true; }, 2000,
                  "The open list draws the choice " + token);
        // The list has finished opening, so the press lands on the row it is meant for.
        let place = "";
        tryVerify(() => {
            const last = place;
            wait(60);
            settle();
            const at = list.itemAtIndex(index)?.mapToItem(null, 0, 0);
            place = [at?.x, at?.y, list.width, list.height].join(" ");
            return place === last && !Ui.moving(list) && box.popup.opened && box.popup.opacity === 1;
        }, 3000, "The open list has come to rest: " + axis);
        click(list.itemAtIndex(index));
        waitForPopup(box.popup, "visible", false, "Choosing closes the list: " + axis);
        compare(box.token, token, "The dialog shows the chosen type");
    }

    // ----- The dialog's own fields, by the titles it draws.

    function valueFields(dialog) {
        return Render.descendants(dialog.contentItem).filter(item => item.visible && item.width > 0 &&
            typeof item.shortPrettyName === "string" && item.shortPrettyName !== "" && typeof item.text === "string");
    }

    function valueField(dialog, title) {
        let field;
        tryVerify(() => { settle(); return !!(field = valueFields(dialog).find(item => item.shortPrettyName === title)); }, 3000,
                  "Create experiment shows a field titled " + title);
        return field;
    }

    // A closed file chooser leaves the window without the keyboard when no window manager gives it back.
    function takeKeyboard() {
        app.requestActivate();
        tryVerify(() => { settle(); return app.active; }, 5000, "The app's window has the keyboard");
    }

    function typeValue(dialog, title, value) {
        const field = valueField(dialog, title);
        takeKeyboard();
        click(field);
        tryVerify(() => { settle(); return field.activeFocus; }, 3000, "A click puts the cursor into the field " + title);
        if (value === "") {
            field.selectAll();
            verify(SettingsProof.key(field, Qt.Key_Delete), "The field can be emptied: " + title);
        } else
            verify(SettingsProof.type(field, value), "The field takes the typed text: " + title);
        settle();
        compare(field.text, value, "The field shows what was typed: " + title);
    }

    function chosen(dialog, kind, file) {
        tryVerify(() => { settle(); return draftField(dialog, kind).fullText === sourcePath(file); }, 14000,
                  "The dialog shows the chosen file " + file);
        verify(dialog.opened, "Choosing a file keeps the dialog open");
    }

    function openMessages() {
        const open = [];
        for (const name of ["refusal.dialog", "change.error"])
            for (const dialog of Probe.objectsNamed(app, name))
                if (dialog.visible)
                    open.push(dialog.message ?? name);
        return open;
    }

    // A change whose calculation is refused is taken back only after that calculation, so wait past it.
    function decided(project) {
        tryVerify(() => { settle(); return !project.calculating && !project.loadingData && !project.draftWaiting; }, 14000,
                  "The calculation the new experiment asked for has ended");
        for (let turn = 0; turn < 5; ++turn) {
            wait(60);
            settle();
        }
        tryVerify(() => !project.calculating, 14000, "Nothing is left to calculate");
    }

    function check_create_undo_data() {
        return ["crystal-cwl", "crystal-tof"].map(type => ({tag: type, type, route: "file", undo: true}));
    }
    function check_create_undo(data) { check_create_type(data); }

    function check_undo_load_data() { return Object.keys(types).map(type => ({tag: type, type})); }

    function rowsOf(project, type) {
        const experiment = project.currentExperiment;
        return Probe.rows(type.form === "powder" ? experiment.pattern : experiment.singleCrystalReflections);
    }

    // The file is chosen with the experiment's own Load button in the Datasets column.
    function loadIntoExperiment(project, type) {
        pressSource(sourceRows(openMenu("table"), "data")[0]);
        let chooser;
        tryVerify(() => {
            settle();
            chooser = SettingsProof.projectFileDialogs(pageControl("group.experiments"), false)
                .find(item => item.title.startsWith("Load measured "));
            return !!chooser;
        }, 8000, "Load opens the file chooser");
        verify(SettingsProof.chooseProjectLocation(chooser, input().paths[type.file], false), "The chooser takes the measured file");
        let question;
        tryVerify(() => {
            settle();
            question = Probe.objectsNamed(app, "dataLoad.options").find(item => item.opened);
            return question || openMessages().length > 0 || (!project.loadingData && holdsFile(project, type));
        }, 14000, "The chosen file is read, asks its question or is refused");
        if (question) {
            for (const essential of question.essentials)
                question.checkEssential(essential.item, calibration[essential.name] ?? calibration[essential.item]);
            settle();
            pressInWindow(question.standardButton(Dialog.Ok), "The load question's OK");
            tryVerify(() => { settle(); return !question.visible; }, 5000, "The answered question closes");
        }
        decided(project);
        compare(openMessages(), [], "The file loads without a refusal");
        verify(holdsFile(project, type), "The experiment holds the file's measured data");
        if (type.points > 0)
            compare(rowsOf(project, type).length, type.points, "Every measured row of the file is in the experiment");
    }

    function holdsFile(project, type) {
        const experiment = project.currentExperiment;
        return !experiment.calculationOnly && experiment.dataFile.endsWith(type.file);
    }

    function state(project, type) {
        const experiment = project.currentExperiment;
        return {
            text: experiment.text.inputText,
            measured: experiment.calculationOnly ? [] : rowsOf(project, type).map(row => [row.x, row.h, row.k, row.l, row.intensityMeas, row.intensityMeasSu])
        };
    }

    function undoAndRedoLoad(project, type, before, when) {
        const loaded = state(project, type);
        verify(project.canUndo, when + ", the load can be undone");
        project.undo();
        decided(project);
        compare(openMessages(), [], when + ", Undo brings up no message");
        compare(project.experiments.count, 1, when + ", Undo of the load keeps the experiment");
        verify(!holdsFile(project, type), when + ", Undo takes the measured data away");
        if (before)
            compare(state(project, type).text, before.text, when + ", Undo gives the experiment as it was before the load");
        verify(project.canRedo, when + ", the undone load can be redone");
        project.redo();
        decided(project);
        compare(openMessages(), [], when + ", Redo brings up no message");
        verify(holdsFile(project, type), when + ", Redo reads the file again");
        const again = state(project, type);
        compare(again.measured, loaded.measured, when + ", Redo gives every measured value back");
        compare(again.text, loaded.text, when + ", Redo gives the experiment as the load left it");
    }

    function check_undo_load(data) {
        const type = types[data.type];
        const ask = Preferences.askDataLoadOptions;
        try {
            Preferences.askDataLoadOptions = false;
            const started = startCreate({kind: "cwl", width: 1280});
            let project = started.project;
            chooseToken(started.draft, "sampleForm", type.form);
            chooseToken(started.draft, "beamMode", type.beam);
            pressInWindow(started.draft.standardButton(Dialog.Ok), "Create");
            tryVerify(() => { settle(); return !started.draft.visible; }, 5000, "Create closes the dialog");
            decided(project);
            compare(project.experiments.count, 1, "The experiment without data is there");
            const before = state(project, type);
            loadIntoExperiment(project, type);
            undoAndRedoLoad(project, type, before, "After the load");

            const target = input().paths["saved-" + data.type];
            verify(Session.saveProjectAs(target, false, false), "The project with the loaded data is saved: " + Session.lastError);
            tryVerify(() => { settle(); return !project.modified; }, 8000, "The save has ended");
            const saved = state(project, type);
            undoAndRedoLoad(project, type, null, "After a save");

            // The project saved without the data and opened again takes the same file.
            project.undo();
            decided(project);
            verify(Session.saveProjectAs(input().paths["empty-" + data.type], false, false),
                   "The project without the data is saved: " + Session.lastError);
            tryVerify(() => { settle(); return !project.modified; }, 8000, "The second save has ended");
            Session.closeProject();
            verify(Session.openProject(target), "The project saved with its data opens again: " + Session.lastError);
            project = Session.project;
            decided(project);
            compare(state(project, type).measured, saved.measured, "The opened project holds every measured value");
            Session.closeProject();
            verify(Session.openProject(input().paths["empty-" + data.type]), "The project saved without data opens again: " + Session.lastError);
            project = Session.project;
            openPage(experimentPage);
            decided(project);
            const opened = state(project, type);
            loadIntoExperiment(project, type);
            undoAndRedoLoad(project, type, opened, "In the opened project");
        } finally {
            for (const name of ["dataLoad.options", "refusal.dialog", "change.error", "experiments.createDialog"])
                for (const dialog of Probe.objectsNamed(app, name))
                    if (dialog.visible)
                        dialog.close();
            Preferences.askDataLoadOptions = ask;
            settle();
        }
    }

    // Two simulated powder experiments fitted together, made with the same dialog, which is left open for the next one.
    function createJointPowders(project, draft) {
        for (const count of [1, 2]) {
            pressInWindow(draft.standardButton(Dialog.Ok), "Create for the joint project");
            tryVerify(() => { settle(); return !draft.visible; }, 5000, "Create closes the dialog");
            decided(project);
            compare(project.experiments.count, count, "The joint project gets its powder experiment");
            if (count === 2) {
                project.analysis.fittingMode = "joint";
                decided(project);
                compare(project.analysis.fittingMode, "joint", "The two experiments are fitted jointly");
            }
            verify(createDialog().opened, "The Create dialog opens for the next experiment");
        }
    }

    function check_create_type(data) {
        const type = types[data.type];
        const ask = Preferences.askDataLoadOptions;
        try {
            Preferences.askDataLoadOptions = false;
            const {project, draft} = startCreate({kind: "cwl", width: 1280});
            if (data.route === "joint")
                createJointPowders(project, draft);
            const held = project.experiments.count;
            chooseToken(draft, "sampleForm", type.form);
            chooseToken(draft, "beamMode", type.beam);
            if (data.route === "file") {
                for (const value of typedValues[data.type])
                    typeValue(draft, ...value);
                pressSource(sourceRows(openMenu("create-data"), "data", true)[0]);
                let chooser;
                tryVerify(() => {
                    settle();
                    chooser = SettingsProof.projectFileDialogs(pageControl("group.experiments"), false)
                        .find(item => item.title.startsWith("Load measured "));
                    return !!chooser;
                }, 8000, "Load data in the dialog opens the file chooser");
                // The user takes a moment to find the file: whatever a choice sets off happens meanwhile.
                decided(project);
                compare(openMessages(), [], "Looking for a file brings up no message");
                compare(project.experiments.count, held, "Looking for a file creates nothing");
                verify(draft.opened, "The dialog is still there while its file is looked for");
                verify(SettingsProof.chooseProjectLocation(chooser, input().paths[type.file], false),
                       "The chooser takes the measured file");
                chosen(draft, "data", type.file);
                compare(Probe.objectsNamed(app, "dataLoad.options").filter(item => item.visible).length, 0,
                        "Nothing is asked: the values are typed and the automatic steps are not to be asked for");
                decided(project);
                compare(openMessages(), [], "The file loads without a refusal");
                compare(project.experiments.count, held, "The chosen file creates nothing before Create");
            }
            pressInWindow(draft.standardButton(Dialog.Ok), "Create");
            tryVerify(() => { settle(); return !draft.visible; }, 5000, "Create closes the dialog");
            decided(project);
            compare(openMessages(), [], "Create brings up no message");
            compare(project.experiments.count, held + 1, "The created experiment stays in the project");
            const experiment = project.currentExperiment;
            compare(experiment.sampleFormToken, type.form, "The experiment has the chosen sample form");
            compare(experiment.beamModeToken, type.beam, "The experiment has the chosen beam mode");
            for (const [title, value] of data.route === "file" ? typedValues[data.type] : [])
                fuzzyCompare(experiment.instrument.parameterNamed(fieldItems[title]).value, Number(value), 1e-9,
                             "The experiment has the value typed into " + title);
            const rows = Probe.rows(type.form === "powder" ? experiment.pattern : experiment.singleCrystalReflections);
            if (data.route === "file") {
                verify(!experiment.calculationOnly && experiment.dataFile.endsWith(type.file),
                       "The experiment keeps the file it was created with");
                if (type.points > 0)
                    compare(rows.length, type.points, "Every measured row of the file is in the experiment");
            } else {
                compare(rows.length > 0, type.simulates,
                        "Without data the experiment simulates a pattern where its type can");
            }
            // Undo of reflections created with their file is create_undo's.
            if (data.undo || data.route !== "file" || type.form === "powder") {
                verify(project.canUndo, "Creating the experiment can be undone");
                project.undo();
                decided(project);
                compare(openMessages(), [], "Undo brings up no message");
                compare(project.experiments.count, held, "One Undo takes the created experiment away and no other");
                if (data.route === "joint")
                    compare(project.analysis.fittingMode, "joint", "The project is still fitted jointly after Undo");
            }
        } finally {
            for (const name of ["dataLoad.options", "refusal.dialog", "change.error", "experiments.createDialog"])
                for (const dialog of Probe.objectsNamed(app, name))
                    if (dialog.visible)
                        dialog.close();
            Preferences.askDataLoadOptions = ask;
            settle();
        }
    }
}
