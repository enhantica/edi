// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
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
                pressSource(sourceRows(openMenu("create-data"), "data", true)[0]);
                let chooser;
                tryVerify(() => {
                    settle();
                    chooser = SettingsProof.projectFileDialogs(pageControl("group.experiments"), false)
                        .find(item => item.title.startsWith("Load measured "));
                    return !!chooser;
                }, 8000, "Load data in the dialog opens the file chooser");
                // The user takes a moment to find the file: whatever becomes of the new experiment happens meanwhile.
                decided(project);
                compare(openMessages(), [], "Looking for a file brings up no message");
                verify(project.draftExperiment, "The new experiment is still there while its file is looked for");
                verify(SettingsProof.chooseProjectLocation(chooser, input().paths[type.file], false),
                       "The chooser takes the measured file");
                answerEssentials(project);
                decided(project);
                compare(openMessages(), [], "The file loads without a refusal");
                compare(project.draftDataCount, 1, "The dialog holds the one loaded file");
            }
            pressInWindow(draft.standardButton(Dialog.Ok), "Create");
            tryVerify(() => { settle(); return !draft.visible; }, 5000, "Create closes the dialog");
            decided(project);
            compare(openMessages(), [], "Create brings up no message");
            compare(project.experiments.count, held + 1, "The created experiment stays in the project");
            const experiment = project.currentExperiment;
            compare(experiment.sampleFormToken, type.form, "The experiment has the chosen sample form");
            compare(experiment.beamModeToken, type.beam, "The experiment has the chosen beam mode");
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
            if (data.route !== "file" || type.form === "powder") {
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

    // The dialog asks for a calibration the file lacks, such as a wavelength, whatever the preference says.
    function answerEssentials(project) {
        let question;
        tryVerify(() => {
            settle();
            question = Probe.objectsNamed(app, "dataLoad.options").find(item => item.opened);
            return question || openMessages().length > 0 || (!project.loadingData && !project.draftWaiting && project.draftDataCount > 0);
        }, 14000, "The chosen file is read, asks its question or is refused");
        if (!question)
            return;
        for (const essential of question.essentials)
            question.checkEssential(essential.item, calibration[essential.name] ?? calibration[essential.item]);
        settle();
        pressInWindow(question.standardButton(Dialog.Ok), "The load question's OK");
        tryVerify(() => { settle(); return !question.visible; }, 5000, "The answered question closes");
    }
}
