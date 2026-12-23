// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import "RenderedTable.js" as Render
import "TooltipSettings.js" as TooltipSettings
import "UiInteraction.js" as Ui

LoadFileMenuSession {
    id: test
    name: "CreateLoadQuestionsSession"

    readonly property var calibration: ({
        "instrument.setup_wavelength": "1.5473",
        "instrument.calib_d_to_tof_offset": "37.25",
        "instrument.calib_d_to_tof_linear": "16000.5",
        "instrument.calib_d_to_tof_quadratic": "0.125"
    })
    readonly property var tofTerms: ["instrument.calib_d_to_tof_linear",
                                     "instrument.calib_d_to_tof_offset",
                                     "instrument.calib_d_to_tof_quadratic"]
    Component { id: clickSpy; SignalSpy { signalName: "clicked" } }

    function check_create_questions_data() {
        const cases = [];
        for (const width of [1280, 360]) {
            for (const kind of ["cwl", "tof", "files", "folder", "series", "replace", "refused"]) {
                for (const answer of kind === "refused" ? ["ok"] :
                     ["cwl", "tof"].includes(kind) ? ["ok", "cancel", "escape"] : ["ok", "cancel"])
                    cases.push({tag: kind + "-" + answer + "-" + width, width, kind, answer});
            }
        }
        return cases;
    }

    function startCreate(data) {
        app.width = 1280;
        app.height = 800;
        resetProject(false);
        const project = Session.project;
        verify(project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})),
               "The ordinary structure reader opens the authored structure");
        compare(project.experiments.count, 0, "The project has no experiment before the first Create");
        if (data.kind === "tof")
            verify(project.setNewExperimentType("beamMode", "time-of-flight"),
                   "The uncalibrated TOF data have a time-of-flight draft");
        openPage(experimentPage);
        app.width = data.width;
        tryCompare(app, "width", data.width, 5000, "The production window uses the requested viewport width");
        settle();
        const draft = createDialog();
        verify(draft.opened, "The actual Create experiment remains the owner beneath the load questions");
        return {project, draft};
    }

    function pressInWindow(item, description) {
        verify(item && item.enabled && Ui.rendered(item), description + " is an enabled rendered control");
        verify(waitForPolish(item), description + " has its final geometry before the pointer press");
        const point = Ui.clickPoint(item);
        verify(point, description + " exposes a pointer position");
        const pos = item.mapToItem(app.contentItem, point.x, point.y);
        verify(pos.x >= 0 && pos.x < app.width && pos.y >= 0 && pos.y < app.height,
               description + " has a pointer position inside the real window");
        const spy = createTemporaryObject(clickSpy, test, {target: item});
        verify(spy && spy.valid, description + " has an observable clicked signal");
        mouseClick(app.contentItem, pos.x, pos.y, Qt.LeftButton);
        tryCompare(spy, "count", 1, 2000, description + " receives the window click exactly once");
    }

    function pressSource(entry) {
        verify(entry && entry.enabled && waitForPolish(entry), "The enabled source has settled menu geometry");
        verify(TooltipClock.movePointer(app.contentItem, 1, 1),
               "The pointer starts away from the newly opened menu row, including when reopening the same menu");
        settle();
        const point = Ui.clickPoint(entry);
        verify(point, "The real source can be hovered before it is chosen");
        verify(TooltipClock.movePointer(entry, point.x, point.y), "The pointer hovers the actual source row");
        tryVerify(() => { settle(); return entry.hovered; }, 3000,
                  "The menu delegate receives the new hover through the real window");
        let tip;
        tryVerify(() => {
            settle();
            tip = SettingsProof.tooltipObjects(app).find(item =>
                TooltipClock.isTooltip(item) && item.text === entry.toolTip &&
                (item.visible || TooltipClock.arm(item)));
            return !!tip;
        }, 3000, "The menu's own tooltip is armed by pointer hover");
        if (!tip.visible)
            verify(TooltipClock.advance(tip.delay), "The actual menu tooltip runs its hover delay");
        tryCompare(tip, "visible", true, 2000, "A menu tooltip is open before the chooser handoff");
        const pos = entry.mapToItem(app.contentItem, point.x, point.y);
        verify(pos.x >= 0 && pos.x < app.width && pos.y >= 0 && pos.y < app.height,
               "The source is chosen at its real position in the window");
        mouseClick(app.contentItem, pos.x, pos.y, Qt.LeftButton);
    }

    function pick(kind) {
        const folder = kind === "folder";
        const owner = pageControl("group.experiments");
        const menu = openMenu("create-data");
        pressSource(sourceRows(menu, "data", true)[folder ? 1 : 0]);
        submitChoice(owner, kind);
    }

    function submitChoice(owner, kind) {
        const folder = kind === "folder";
        let chooser;
        tryVerify(() => {
            settle();
            chooser = SettingsProof.projectFileDialogs(owner, folder).find(item =>
                item.title === (folder ? "Choose a folder of data files" : "Load measured data"));
            return !!chooser;
        }, 8000, "The native chooser actually opens before delivering the file or folder");
        if (kind === "files") {
            const selection = input().selections[2];
            chooser.currentFolder = selection.folder;
            chooser.currentFiles = selection.files.map(file => Qt.resolvedUrl(file));
            compare(Array.from(chooser.selectedFiles, String).sort(), selection.files.slice().sort(),
                    "The open chooser holds both authored measurement URLs before it delivers them");
            // Return the selection at the same boundary as chooseProjectLocation does for a single file.
            chooser.accepted();
            chooser.close();
        } else {
            const file = kind === "tof" ? "uncalibrated.gsa" :
                kind === "series" ? "series_two_theta.h5" :
                kind === "refused" ? "corrupt.xye" :
                kind === "replace" ? "second.xye" : "values.xye";
            const url = folder ? input().selections[2].folder : input().paths[file];
            verify(SettingsProof.chooseProjectLocation(chooser, url, folder),
                   "The actual native chooser accepts the independently authored selection");
        }
        tryVerify(() => { settle(); return !chooser.visible; }, 5000,
                  "The picker has closed before the load question is answered");
    }

    function openedQuestion(name) {
        let question;
        tryVerify(() => {
            settle();
            const open = Probe.objectsNamed(app, name).filter(item => item.opened);
            if (open.length !== 1)
                return false;
            question = open[0];
            return true;
        }, 10000, "Exactly one real follow-up opens after the chooser: " + name);
        verify(waitForPolish(question.contentItem), "The follow-up finishes layout before measuring its frame");
        return question;
    }

    function withinWindow(question) {
        const bg = question.background;
        verify(bg && bg.width > 0 && bg.height > 0, "The actual follow-up has a drawn dialog frame");
        const frame = bg.mapToItem(app.contentItem, 0, 0, bg.width, bg.height);
        return {x: frame.x, y: frame.y, width: frame.width, height: frame.height,
                contained: frame.x >= -1 && frame.y >= -1 &&
                    frame.x + frame.width <= app.contentItem.width + 1 &&
                    frame.y + frame.height <= app.contentItem.height + 1};
    }

    function answerQuestion(question, answer) {
        const frame = withinWindow(question);
        const title = question.title;
        try {
            if (answer === "escape")
                verify(managedKeyboard && SettingsProof.key(question.contentItem, Qt.Key_Escape),
                       "Escape goes through the keyboard to the open question's managed X window");
            else
                pressInWindow(question.standardButton(answer === "ok" ? Dialog.Ok : Dialog.Cancel),
                              title + " " + answer);
            tryVerify(() => { settle(); return !question || !question.visible; }, 5000,
                      "The pointer answer closes its own question");
        } finally {
            verify(frame.contained, "The whole " + title + " dialog fits inside the " + app.width +
                   " px window: " + JSON.stringify(frame));
        }
    }

    function focusCalibration(question, key) {
        const field = findChild(question.contentItem, "dataLoad.essential." + key);
        Ui.scrollIntoView(field);
        const point = Ui.clickPoint(field);
        verify(point, "The calibration field exposes an actual pointer target");
        const at = field.mapToItem(app.contentItem, point.x, point.y);
        verify(at.x >= 0 && at.x < app.width && at.y >= 0 && at.y < app.height,
               "The calibration field's pointer position is inside the real window");
        mouseClick(app.contentItem, at.x, at.y, Qt.LeftButton);
        tryVerify(() => { settle(); return field.activeFocus; }, 5000,
                  "The clicked calibration field receives keyboard focus after the chooser closes");
        return field;
    }

    function options(draft, answer, expectedEssentials, replacementSetup = false) {
        const question = openedQuestion("dataLoad.options");
        if (draft)
            verify(draft.opened && !draft.standardButton(Dialog.Ok).enabled,
                   "Create is still underneath the unanswered load");
        if (expectedEssentials !== undefined)
            compare(question.essentials.map(entry => entry.item).sort(), expectedEssentials.slice().sort(),
                    "The question asks for the calibration absent from this independently authored file");
        if (answer === "ok") {
            for (const essential of question.essentials) {
                const value = calibration[essential.name] ?? calibration[essential.item];
                verify(value !== undefined, "Each requested calibration has an authored numerical answer");
                if (replacementSetup || !managedKeyboard) {
                    // This prerequisite supplies the calibration through the real question's validation.
                    // CWL and TOF separately exercise pointer focus and keyboard input in these fields.
                    question.checkEssential(essential.item, value);
                    continue;
                }
                const field = focusCalibration(question, essential.item);
                verify(SettingsProof.type(field, value), "Typing reaches the focused calibration field in its real window");
                compare(field.text, value, "The actual field contains the typed calibration");
            }
            for (const option of ["excludedRegions", "background", "scale"]) {
                const box = findChild(question.contentItem, "dataLoad." + option);
                if (box?.visible && box.checked) {
                    const point = box.indicator.mapToItem(app.contentItem, box.indicator.width / 2, box.indicator.height / 2);
                    mouseClick(app.contentItem, point.x, point.y, Qt.LeftButton);
                    tryCompare(box, "checked", false, 2000, "The user can decline the automatic step " + option);
                }
            }
        }
        if (answer === "escape")
            focusCalibration(question, question.essentials[0].item);
        answerQuestion(question, answer);
    }

    function saveCalibration(draft, project, keys) {
        const parameters = project.draftExperiment.instrument;
        for (const key of keys)
            compare(parameters.parameterNamed(key.split(".")[1]).value, Number(calibration[key]),
                    "The accepted draft holds the exact typed calibration for " + key);
        pressInWindow(draft.standardButton(Dialog.Ok), "Create keeps the experiment with the typed calibration");
        tryVerify(() => { settle(); return !draft.visible && !project.draftExperiment; }, 5000,
                  "Creating the accepted experiment finishes the draft before saving");
        const experimentFile = "experiments/" + project.currentExperiment.name + ".edi";
        const location = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "calibrated");
        verify(Session.saveAs(location), "The ordinary Save As writes the project with its accepted measurement");
        const tags = keys.map(key => new RegExp("^_" + key.replace(".", "\\.") + "[\\t ]+(\\S+)", "m"));
        let tokens;
        tryVerify(() => {
            settle();
            const file = SettingsProof.fileObservation(location, experimentFile);
            tokens = tags.map(tag => tag.exec(file.text));
            return file.exists && tokens.every(Boolean);
        }, 12000, "The saved experiment file publishes every required calibration tag");
        for (let index = 0; index < keys.length; ++index)
            compare(Number(tokens[index][1]), Number(calibration[keys[index]]),
                    "The saved experiment keeps every typed digit of " + keys[index]);
        console.info("CREATE_CALIBRATION_SAVED " + JSON.stringify({
            file: experimentFile, values: keys.map((key, index) => [key, tokens[index][1]])
        }));
    }

    function usable(draft, project, leaves, count = 1, tof = false) {
        const path = draftField(draft, "data");
        const load = findChild(draft.contentItem, "experiments.createDialog.loadData");
        const instrument = findChild(draft.contentItem, "experiments.createDialog.loadResolution");
        tryVerify(() => {
            settle();
            return !project.calculating && !project.loadingData && !project.draftWaiting &&
                draft.opened && draft.standardButton(Dialog.Ok).enabled && load.enabled && instrument.enabled;
        }, 14000, "Create again accepts both Load actions and Create after the answer");
        if (leaves.length === 0) {
            compare(path.text, "", "The canceled or refused choice leaves the displayed No file placeholder");
            compare(project.draftDataCount, 0, "The unanswered file publishes no measured data");
            for (const key of ["sampleForm", "beamMode"])
                verify(Ui.experimentTypeField(test, draft, key).enabled,
                       "The empty Create experiment again permits changing " + key);
            compare(project.draftExperiment.beamModeToken, tof ? "time-of-flight" : "constant wavelength",
                    "The unanswered file keeps the independently chosen beam mode");
            const probe = Ui.experimentTypeField(test, draft, "radiationProbe");
            compare(probe.enabled, !tof, "Radiation has a choice for CWL and only neutron is available for TOF");
            if (tof)
                compare(probe.token, "neutron", "The recovered TOF experiment keeps the only supported radiation");
        } else {
            tryCompare(project, "draftDataCount", count, 5000, "The answered load publishes the exact dataset count");
            verify(path.text !== "" && path.fullText !== "", "Create visibly shows its accepted data selection");
            if (count === 1)
                verify(path.fullText.endsWith(leaves[0]), "The Create path ends in the independently selected file");
            else {
                verify(path.fullText.startsWith(count + " files"), "Create shows the two-file selection in its Data row");
                const files = Probe.rows(project.experiments).map(row => row.experiment?.dataFile ?? "");
                verify(leaves.every(leaf => files.some(file => file.endsWith(leaf))),
                       "The draft contains both independently selected measurements");
            }
        }
    }

    function replacement(draft, project, answer) {
        // ADR-0149 exempts still-uncommitted draft files from the destructive
        // replacement confirmation. A second choice in Create still uses options.
        pick("cwl");
        options(draft, "ok", ["instrument.setup_wavelength"], true);
        usable(draft, project, ["values.xye"]);
        pick("replace");
        options(draft, answer, undefined, true);
        const retained = answer === "ok" ? "second.xye" : "values.xye";
        usable(draft, project, [retained]);

        // Once Create commits the draft, the real Replace menu must ask first.
        pressInWindow(draft.standardButton(Dialog.Ok), "Create keeps the experiment before the replacement control");
        tryVerify(() => { settle(); return !draft.visible; }, 5000, "The first draft has been created");
        const owner = pageControl("group.experiments");
        const menu = openMenu("table-replace");
        pressSource(sourceRows(menu, "data")[0]);
        answerQuestion(openedQuestion("datasets.replaceData"), answer);
        if (answer === "ok") {
            submitChoice(owner, "cwl");
            options(null, "ok", undefined, true);
        }
        const leaf = answer === "ok" ? "values.xye" : retained;
        tryVerify(() => !project.loadingData && project.currentExperiment.dataFile.endsWith(leaf),
                  10000, "The real replacement answer publishes the chosen file or preserves the old one");
    }

    function check_create_questions(data) {
        const original = TooltipSettings.level(Preferences);
        const ask = Preferences.askDataLoadOptions;
        try {
            TooltipSettings.setLevel(Preferences, "All");
            Preferences.askDataLoadOptions = true;
            const {project, draft} = startCreate(data);
            if (data.kind === "replace") {
                replacement(draft, project, data.answer);
                return;
            }
            pick(data.kind);
            let accepted = data.answer === "ok";
            let leaves = [];
            let count = 1;
            if (data.kind === "refused") {
                const error = openedQuestion("refusal.dialog");
                verify(error.message.length > 0, "The refused real file is explained in the error popup");
                answerQuestion(error, "ok");
                accepted = false;
            } else if (data.kind === "files" || data.kind === "folder" || data.kind === "series") {
                const series = data.kind === "series";
                const question = openedQuestion(series ? "datasets.fileSeries" : "datasets.choice");
                if (accepted && series)
                    pressInWindow(findChild(question.contentItem, "datasets.fileSeries.first"), "First pattern only");
                answerQuestion(question, data.answer);
                if (accepted) {
                    options(draft, "ok");
                    leaves = series ? ["series_two_theta.h5"] :
                        input().selections[2].files.map(file => file.split("/").pop());
                    count = leaves.length;
                }
            } else {
                const tof = data.kind === "tof";
                options(draft, data.answer, tof ? tofTerms : ["instrument.setup_wavelength"]);
                if (accepted)
                    leaves = [tof ? "uncalibrated.gsa" : "values.xye"];
            }
            usable(draft, project, leaves, count, data.kind === "tof");
            if (accepted && ["cwl", "tof"].includes(data.kind)) {
                saveCalibration(draft, project, data.kind === "tof" ? tofTerms : ["instrument.setup_wavelength"]);
                return;
            }
            pressInWindow(draft.standardButton(Dialog.Cancel), "Create Cancel after the follow-up");
            tryCompare(project.experiments, "count", 0, 5000,
                       "Cancel returns the structure-only project after the follow-up path");
        } finally {
            for (const name of ["datasets.fileSeries", "datasets.replaceData", "refusal.dialog", "change.error"])
                for (const question of Probe.objectsNamed(app, name))
                    if (question.visible)
                        question.close();
            TooltipSettings.setLevel(Preferences, original);
            Preferences.askDataLoadOptions = ask;
            app.width = 1280;
        }
    }
}
