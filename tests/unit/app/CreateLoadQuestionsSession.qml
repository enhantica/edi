// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import OnboardingAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import "RenderedTable.js" as Render
import "TooltipSettings.js" as TooltipSettings
import "UiInteraction.js" as Ui

LoadFileMenuSession {
    id: test
    name: "CreateLoadQuestionsSession"
    asksInStatusBar: true

    readonly property var calibration: ({
        "instrument.setup_wavelength": "1.5473",
        "instrument.calib_d_to_tof_offset": "37.25",
        "instrument.calib_d_to_tof_linear": "16000.5",
        "instrument.calib_d_to_tof_quadratic": "0.125"
    })
    // The same values under the titles of Create experiment's fields.
    readonly property var typedCalibration: ({
        cwl: [["Wavelength", "instrument.setup_wavelength"]],
        tof: [["TOF offset", "instrument.calib_d_to_tof_offset"], ["TOF linear", "instrument.calib_d_to_tof_linear"],
              ["TOF quadratic", "instrument.calib_d_to_tof_quadratic"]]
    })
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

    readonly property url lbco: fixture({file: "easydiffraction/structures/lbco.cif"})

    // Opens the kept project before the first case, so that no case pays for it.
    function check_ground() { structureProject(lbco); }

    function startCreate(data) {
        const project = structureProject(lbco);
        if (data.kind === "tof")
            verify(project.setNewExperimentType("beamMode", "time-of-flight"),
                   "The uncalibrated TOF data have a time-of-flight draft");
        app.width = data.width;
        tryCompare(app, "width", data.width, 5000, "The production window uses the requested viewport width");
        // A window manager gives the window its new size a moment before its content.
        tryCompare(app.contentItem, "width", data.width, 5000, "The window's content takes the requested width");
        settle();
        if (data.width === 360) {
            const sidebar = findChild(Ui.page(app), "workflow.experiment.sidebarHost");
            if (!Ui.exposed(sidebar))
                Ui.click(this, Probe, app, "appBar.button.sideBar");
            // A side that slides in takes no press until it stands at the window's left edge (edi ADR-0103).
            tryVerify(() => { settle(); return !InputPause.active && Ui.exposed(sidebar) && Math.abs(sidebar.width - data.width) <= 1 &&
                                               Math.abs(sidebar.mapToItem(app.contentItem, 0, 0).x) <= 1; },
                      5000, "The actual narrow Experiment sidebar is exposed before opening Create");
        }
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

    function pick(kind, selection = input().selections[2]) {
        const folder = kind === "folder";
        const owner = pageControl("group.experiments");
        const menu = openMenu("create-data");
        pressSource(sourceRows(menu, "data", true)[folder ? 1 : 0]);
        submitChoice(owner, kind, selection);
    }

    function submitChoice(owner, kind, selection = input().selections[2]) {
        const folder = kind === "folder";
        let chooser;
        tryVerify(() => {
            settle();
            chooser = SettingsProof.projectFileDialogs(owner, folder).find(item =>
                item.title === (folder ? "Choose a folder of data files" : "Load measured data"));
            return !!chooser;
        }, 8000, "The native chooser actually opens before delivering the file or folder");
        if (kind === "files") {
            chooser.currentFolder = selection.folder;
            chooser.currentFiles = selection.files.map(file => Qt.resolvedUrl(file));
            compare(Array.from(chooser.selectedFiles, String).sort(), selection.files.slice().sort(),
                    "The open chooser holds every authored measurement URL before it delivers them");
            // Return the selection at the same boundary as chooseProjectLocation does for a single file.
            chooser.accepted();
            chooser.close();
        } else {
            const file = kind === "tof" ? "uncalibrated.gsa" :
                kind === "series" ? "series_two_theta.h5" :
                kind === "refused" ? "corrupt.xye" :
                kind === "replace" ? "second.xye" : "values.xye";
            const url = folder ? selection.folder : input().paths[file];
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
            // OK can open the file chooser at once, and settle() keeps the clock still beside one: the question closes only
            // as the clock advances.
            if (question && question.visible)
                OnboardingProbe.advanceClock(1000);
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
            verify(draft.opened && !createButton(draft).enabled,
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
        if (answer === "escape") {
            const box = findChild(question.contentItem, "dataLoad.scale");
            verify(box?.visible, "The question offers an automatic step to click before Escape");
            // Weston leaves the keyboard with the closed file chooser, where a desktop returns it to the window.
            // The question gets it here; the clicks below must then leave Escape to it.
            if (app.activeFocusItem === null) {
                app.requestActivate();
                tryVerify(() => !app.active || app.activeFocusItem !== null, 5000, "The closed file chooser gives up the keyboard");
                question.forceActiveFocus();
                verify(question.activeFocus, "The open question has the keyboard before the clicks");
            }
            for (const turn of [1, 2]) {
                const point = box.indicator.mapToItem(app.contentItem, box.indicator.width / 2, box.indicator.height / 2);
                mouseClick(app.contentItem, point.x, point.y, Qt.LeftButton);
            }
        }
        answerQuestion(question, answer);
    }

    function typeCalibration(draft, kind) {
        for (const [title, key] of typedCalibration[kind])
            typeValue(draft, title, calibration[key]);
    }

    function saveCalibration(draft, project, kind) {
        const keys = typedCalibration[kind].map(([, key]) => key);
        for (const [title, key] of typedCalibration[kind])
            compare(valueField(draft, title).text, calibration[key], "The field still shows the exact typed calibration for " + key);
        pressInWindow(createButton(draft), "Create keeps the experiment with the typed calibration");
        tryVerify(() => { settle(); return !draft.visible; }, 14000, "Creating the experiment closes the dialog before saving");
        decided(project);
        compare(project.experiments.count, 1, "Create makes the one experiment");
        for (const key of keys)
            compare(project.currentExperiment.instrument.parameterNamed(key.split(".")[1]).value, Number(calibration[key]),
                    "The created experiment holds the exact typed calibration for " + key);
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

    function usable(draft, project, leaves, count = 1, tof = false, refused = "") {
        const path = draftField(draft, "data");
        const load = findChild(draft.contentItem, "experiments.createDialog.loadData");
        const instrument = findChild(draft.contentItem, "experiments.createDialog.loadResolution");
        tryVerify(() => {
            settle();
            return !project.calculating && !project.loadingData &&
                draft.opened && createButton(draft).enabled === (refused === "") && load.enabled && instrument.enabled;
        }, 14000, "Create again accepts both Load actions, and Create itself unless a refused file is named");
        compare(project.experiments.count, 0, "Whatever was answered, nothing is in the project before Create");
        if (leaves.length === 0) {
            compare(path.fullText, refused === "" ? "" : sourcePath(refused),
                    "A canceled choice leaves the No file placeholder, and a refused file is named in its row");
            for (const key of ["sampleForm", "beamMode"])
                verify(Ui.experimentTypeField(test, draft, key).enabled,
                       "The empty Create experiment again permits changing " + key);
            compare(Ui.experimentTypeField(test, draft, "beamMode").token, tof ? "time-of-flight" : "constant wavelength",
                    "The unanswered file keeps the independently chosen beam mode");
            const probe = Ui.experimentTypeField(test, draft, "radiationProbe");
            verify(probe.enabled, "With no file chosen the probe can be changed, for a time-of-flight experiment too");
            if (tof)
                compare(probe.token, "neutron", "The recovered TOF experiment keeps its radiation");
        } else {
            verify(path.text !== "" && path.fullText !== "", "Create visibly shows its accepted data selection");
            if (count === 1)
                verify(path.fullText.endsWith(leaves[0]), "The Create path ends in the independently selected file");
            else
                verify(path.fullText.startsWith(count + " files"), "Create shows the two-file selection in its Data row");
        }
    }

    // How many experiments several files give is three_files' (CreateCollectsSession).
    function createsWith(draft, project, leaves) {
        pressInWindow(createButton(draft), "Create with the selected files");
        tryVerify(() => { settle(); return !draft.visible; }, 20000, "Create closes the dialog");
        decided(project);
        const files = Probe.rows(project.experiments).map(row => row.experiment?.dataFile ?? "");
        verify(leaves.every(leaf => files.some(file => file.endsWith(leaf))),
               "The project holds every independently selected measurement: " + files);
        project.undo();
        decided(project);
        compare(project.experiments.count, 0, "One Undo returns the structure-only project");
    }

    function replacement(draft, project, answer) {
        // Nothing is in the project yet, so another choice in Create replaces the first without a confirmation (ADR-0149).
        // It still asks its own load question.
        pick("cwl");
        options(draft, "ok", [], true);
        usable(draft, project, ["values.xye"]);
        pick("replace");
        options(draft, answer, [], true);
        const retained = answer === "ok" ? "second.xye" : "values.xye";
        usable(draft, project, [retained]);

        // Once Create commits the draft, the real Replace menu must ask first.
        pressInWindow(createButton(draft), "Create keeps the experiment before the replacement control");
        tryVerify(() => { settle(); return !draft.visible; }, 14000, "The first experiment has been created");
        decided(project);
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
            if (["cwl", "tof"].includes(data.kind) && data.answer === "ok")
                typeCalibration(draft, data.kind);
            pick(data.kind);
            let accepted = data.answer === "ok";
            let leaves = [];
            let count = 1;
            if (data.kind === "refused") {
                refusedWithReason(draft, "the refused real file");
                accepted = false;
            } else if (data.kind === "files" || data.kind === "folder" || data.kind === "series") {
                const series = data.kind === "series";
                const question = openedQuestion(series ? "datasets.fileSeries" : "datasets.choice");
                if (accepted && series)
                    pressInWindow(findChild(question.contentItem, "datasets.fileSeries.first"), "First pattern only");
                answerQuestion(question, data.answer);
                if (accepted) {
                    options(draft, "ok", []);
                    leaves = series ? ["series_two_theta.h5"] :
                        input().selections[2].files.map(file => file.split("/").pop());
                    count = leaves.length;
                }
            } else {
                const tof = data.kind === "tof";
                options(draft, data.answer, []);
                if (accepted)
                    leaves = [tof ? "uncalibrated.gsa" : "values.xye"];
            }
            usable(draft, project, leaves, count, data.kind === "tof", data.kind === "refused" ? "corrupt.xye" : "");
            if (accepted && ["cwl", "tof"].includes(data.kind)) {
                saveCalibration(draft, project, data.kind);
                return;
            }
            if (accepted) {
                createsWith(draft, project, leaves);
                return;
            }
            pressInWindow(cancelButton(draft), "Create Cancel after the follow-up");
            tryCompare(project.experiments, "count", 0, 5000,
                       "Cancel leaves the structure-only project after the follow-up path");
        } finally {
            closeEverything();
            TooltipSettings.setLevel(Preferences, original);
            Preferences.askDataLoadOptions = ask;
            app.width = 1280;
        }
    }
}
