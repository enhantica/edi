// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import PatternPolishAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

// Create experiment only collects: its type, instrument file, values, data file and answers reach the project with
// Create, as one undo step. The fields are found by the titles the dialog draws.
CreateEveryTypeSession {
    id: test
    name: "CreateCollectsSession"

    readonly property var wavelength: [["Wavelength", "1"]]
    readonly property var conversion: [["TOF offset", "0"], ["TOF linear", "7000"], ["TOF quadratic", "0"]]
    readonly property var doublet: [["Wavelength 1", "1"], ["Wavelength 2", ""], ["Intensity ratio 2/1", ""]]
    // What each file states, read from its own text (test_create_collects_until_create.py writes or cites it).
    readonly property var kinds: ({
        cwl: {beam: "constant wavelength", start: wavelength, instrument: "beam.prm", given: [["Wavelength", "1.01"]],
              typed: ["Wavelength", "1.25"], data: "values.xye", points: 3},
        xray: {beam: "constant wavelength", probe: "xray", start: doublet, instrument: "tube.prm",
               given: [["Wavelength 1", "1.5405"], ["Wavelength 2", "1.5443"], ["Intensity ratio 2/1", "0.5"]],
               typed: ["Intensity ratio 2/1", "0.25"], data: "values.xye", points: 3},
        tof: {beam: "time-of-flight", start: conversion, instrument: "conversion.instprm",
              given: [["TOF offset", "-9.19"], ["TOF linear", "7476.91"], ["TOF quadratic", "-1.54"]],
              typed: ["TOF offset", "3.5"], data: "late.gsa", points: 3}
    })

    // ----- The project behind the dialog, as the user sees it and as its folder holds it.

    function begin(existing) {
        app.width = 1280;
        app.height = 800;
        Preferences.askDataLoadOptions = true;
        resetProject(false);
        const project = Session.project;
        verify(project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})), "The project holds a structure");
        openPage(experimentPage);
        if (existing)
            verify(project.createExperiment(), "The project holds an experiment of its own");
        project.title = "Kept";
        decided(project);
        verify(Session.save() || Session.lastError === "", "The project is saved before the dialog opens: " + Session.lastError);
        tryVerify(() => { settle(); return !project.modified && !project.saving; }, 8000, "The save has ended");
        project.title = "Undone";
        project.undo();
        decided(project);
        verify(project.canUndo && project.canRedo && !project.modified, "The project has steps to undo and to redo");
        return project;
    }

    function drawnTexts(name) {
        return Probe.objectsNamed(app, name).filter(item => Ui.rendered(item))
            .map(item => Render.texts(item).map(text => text.text));
    }

    function behind(project) {
        const status = {};
        for (const name of ["project", "structures", "experiments", "parameters", "warnings"])
            status[name] = String(findChild(app, "statusBar." + name).valueText);
        const messages = status.warnings;
        delete status.warnings;
        const curves = [];
        for (const chart of Probe.objectsNamed(app, "chart").filter(item => Ui.rendered(item)))
            for (const line of PatternProof.series(chart, "chart.series."))
                curves.push([line.name, line.points.filter(point => isFinite(point.y)).map(point => [point.x, point.y])]);
        const folder = SettingsProof.projectFolderBytes("file://" + project.path);
        verify(Object.keys(folder).length > 0, "The saved project's folder can be read: " + project.path);
        return {
            "the rows of Experiments": [project.experiments.count, drawnTexts("experiments.list")],
            "the experiment selector": drawnTexts("mainArea.blocks"),
            "the drawn curves": curves,
            "the counts in the status bar": status,
            "the number of Messages": messages,
            "Undo": [project.canUndo, project.undoLabel],
            "Redo": [project.canRedo, project.redoLabel],
            "the unsaved mark": project.modified,
            "the project's files": folder
        };
    }

    function unchanged(project, before, when, but = [], asking = false) {
        if (asking) {
            wait(60);
            settle();
            tryVerify(() => !project.calculating, 14000, "Nothing is left to calculate while the question is open");
        } else
            decided(project);
        const now = behind(project);
        for (const part of Object.keys(before).filter(name => !but.includes(name)))
            verify(JSON.stringify(now[part]) === JSON.stringify(before[part]),
                   when + ", nothing behind the dialog changes, so neither do " + part +
                   (part === "the drawn curves" || part === "the project's files" ? "" :
                    ": " + JSON.stringify(before[part]) + " became " + JSON.stringify(now[part])));
    }

    // ----- What the fields show and take.

    function sameValue(text, expected) {
        return expected === "" ? text === "" : text !== "" && Math.abs(Number(text) - Number(expected)) <= 1e-9 * Math.max(1, Math.abs(expected));
    }

    function showsValues(dialog, expected, when) {
        const shown = () => valueFields(dialog).map(item => [item.shortPrettyName, item.text]);
        try {
            tryVerify(() => {
                settle();
                const now = shown();
                return now.length === expected.length &&
                    now.every(([title, text], index) => title === expected[index][0] && sameValue(text, expected[index][1]));
            }, 4000, "The fields show their values");
        } catch (failure) {
            fail(when + ", the fields show " + JSON.stringify(expected) + ", not " + JSON.stringify(shown()));
        }
        verify(valueFields(dialog).every(item => item.enabled && !item.readOnly), when + ", every field can be edited");
    }

    function drawnReason(dialog) {
        const red = String(Style.Colors.red);
        return Render.texts(dialog.contentItem).filter(item => String(item.color) === red);
    }

    function createButton(dialog) { return dialog.standardButton(Dialog.Ok); }

    function chooseInstrument(dialog, file) {
        choose(draftChooser("instrument"), file, null, accept => accept());
        chosen(dialog, "instrument", file);
    }

    function openQuestion(dialog, file) {
        choose(draftChooser("data"), file, null, accept => accept());
        const question = openedQuestion("dataLoad.options");
        verify(!createButton(dialog).enabled, "Create waits for the answers about the data file");
        return question;
    }

    function answerSteps(question, off = []) {
        for (const step of ["excludedRegions", "background", "scale"]) {
            const box = findChild(question.contentItem, "dataLoad." + step);
            verify(box?.visible && box.checked, "Load measured data keeps the automatic step " + step);
        }
        const copy = findChild(question.contentItem, "dataLoad.copy");
        verify(copy, "Load measured data keeps the choice to copy the data");
        for (const step of off) {
            const box = findChild(question.contentItem, "dataLoad." + step);
            verify(box?.visible, "The choice is offered: " + step);
            if (box.checked)
                mouseClick(box, box.leftPadding + box.indicator.width / 2, box.topPadding + box.indicator.height / 2);
            compare(box.checked, false, "The choice can be declined: " + step);
        }
        answerQuestion(question, "ok");
    }

    function chooseData(dialog, file, off = []) {
        const question = openQuestion(dialog, file);
        compare(question.essentials.map(entry => entry.item), [], "Load measured data asks for no value that Create experiment shows");
        compare(valueFields(question).length, 0, "Load measured data shows no value field here");
        answerSteps(question, off);
        chosen(dialog, "data", file);
    }

    function chooseKind(dialog, kind) {
        chooseToken(dialog, "beamMode", kind.beam);
        if (kind.probe)
            chooseToken(dialog, "radiationProbe", kind.probe);
    }

    function pressCreate(dialog) {
        tryVerify(() => { settle(); return createButton(dialog).enabled; }, 14000, "Create is on once everything is chosen");
        pressInWindow(createButton(dialog), "Create");
    }

    function create(project, dialog, count) {
        pressCreate(dialog);
        tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
        decided(project);
        compare(openMessages(), [], "Create brings up no message");
        compare(project.experiments.count, count + 1, "Create adds the one experiment");
        return project.currentExperiment;
    }

    function holdsValues(experiment, expected, when) {
        for (const [title, value] of expected) {
            const parameter = experiment.instrument.parameterNamed(fieldItems[title]);
            if (value === "")
                verify(!parameter || !parameter.value, when + ", the experiment has no " + title);
            else
                fuzzyCompare(parameter.value, Number(value), 1e-9, when + ", the experiment has the value of the field " + title);
        }
    }

    function replaced(values, change) {
        return values.map(row => row[0] === change[0] ? change : row);
    }

    function closeEverything() {
        for (const name of ["dataLoad.options", "refusal.dialog", "change.error", "experiments.createDialog"])
            for (const dialog of Probe.objectsNamed(app, name))
                if (dialog.visible)
                    dialog.close();
        settle();
    }

    // ----- (a), (b), (f): every step, then Cancel, Escape or Create.

    function check_collect_data() {
        const cases = [];
        for (const kind of Object.keys(kinds))
            for (const end of ["cancel", "escape", "create"])
                for (const project of ["first", "second"])
                    cases.push({tag: [kind, end, project].join("-"), kind, end, existing: project === "second"});
        return cases;
    }

    function check_collect(data) {
        const kind = kinds[data.kind];
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(data.existing);
            const count = project.experiments.count;
            const before = behind(project);
            const dialog = createDialog();
            unchanged(project, before, "With the dialog open");
            chooseKind(dialog, kind);
            unchanged(project, before, "After the type is chosen");
            chooseInstrument(dialog, kind.instrument);
            showsValues(dialog, kind.given, "After the instrument file");
            unchanged(project, before, "After the instrument file is chosen");
            typeValue(dialog, ...kind.typed);
            unchanged(project, before, "After a value is typed");
            const question = openQuestion(dialog, kind.data);
            unchanged(project, before, "While Load measured data asks", [], true);
            compare(question.essentials.map(entry => entry.item), [], "Load measured data asks for no value that Create experiment shows");
            answerSteps(question);
            chosen(dialog, "data", kind.data);
            const values = replaced(kind.given, kind.typed);
            showsValues(dialog, values, "After the data file");
            unchanged(project, before, "After the data file is chosen and its steps answered");

            if (data.end !== "create") {
                if (data.end === "escape") {
                    takeKeyboard();
                    click(draftField(dialog, "data"));
                    verify(SettingsProof.key(dialog.contentItem, Qt.Key_Escape), "Escape reaches the dialog's window");
                } else
                    pressInWindow(dialog.standardButton(Dialog.Cancel), "Cancel");
                tryVerify(() => { settle(); return !dialog.visible; }, 5000, "The dialog closes");
                unchanged(project, before, "After " + data.end);
                return;
            }

            const experiment = create(project, dialog, count);
            holdsValues(experiment, values, "After Create");
            verify(!experiment.calculationOnly && experiment.dataFile.endsWith(kind.data), "The experiment holds the chosen data file");
            compare(experiment.instrumentFile.split("/").pop(), kind.instrument, "The experiment holds the chosen instrument file");
            compare(Probe.rows(experiment.pattern).length, kind.points, "Every measured point is in the experiment");
            const created = behind(project);
            project.undo();
            // Undo leads back to the saved project, with Create as the step to redo. What a load reported stays reported.
            unchanged(project, before, "After one Undo", ["Redo", "the number of Messages"]);
            verify(project.canRedo, "Create can be redone");
            project.redo();
            decided(project);
            project.currentExperimentIndex = count;
            unchanged(project, created, "After Redo", ["the number of Messages"]);
            holdsValues(project.currentExperiment, values, "After Redo");
            compare(Probe.rows(project.currentExperiment.pattern).length, kind.points, "Redo brings every measured point back");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- (c): the fields of each type.

    function check_start_fields() {
        const project = begin(false);
        const dialog = createDialog();
        try {
            for (const type of [
                {form: "powder", beam: "constant wavelength", probe: "neutron", fields: wavelength, hint: "wavelength"},
                {form: "powder", beam: "constant wavelength", probe: "xray", fields: doublet, hint: "wavelength"},
                {form: "powder", beam: "constant wavelength", probe: "neutron", fields: wavelength, hint: "wavelength"},
                {form: "powder", beam: "time-of-flight", fields: conversion, hint: "d-to-TOF conversion"},
                {form: "single crystal", beam: "time-of-flight", fields: []},
                {form: "single crystal", beam: "constant wavelength", probe: "neutron", fields: wavelength}
            ]) {
                const name = [type.probe ?? "", type.form, type.beam].join(" ");
                chooseToken(dialog, "sampleForm", type.form);
                chooseToken(dialog, "beamMode", type.beam);
                if (type.probe)
                    chooseToken(dialog, "radiationProbe", type.probe);
                showsValues(dialog, type.fields, "For " + name);
                verify(createButton(dialog).enabled, "The start values can be created: " + name);
                for (const field of valueFields(dialog))
                    compare(field.placeholderText, ["Wavelength 2", "Intensity ratio 2/1"].includes(field.shortPrettyName) ? "optional" : "",
                            "Only the second line and its ratio are optional: " + field.shortPrettyName);
                if (!type.hint)
                    continue;
                const texts = Render.texts(dialog.contentItem);
                const top = text => {
                    const item = texts.find(each => each.text === text);
                    verify(item, "The dialog shows the text of the approved design: " + text);
                    return item.mapToItem(dialog.contentItem, 0, 0).y;
                };
                const places = [top("Type"), top("Instrument"), top("Load an instrument file, or set the " + type.hint + " here."),
                                draftField(dialog, "instrument").mapToItem(dialog.contentItem, 0, 0).y,
                                valueFields(dialog)[0].mapToItem(dialog.contentItem, 0, 0).y, top("Data")];
                verify(places.every((y, index) => index === 0 || y > places[index - 1]),
                       "The values stand under the instrument file and above Data: " + places);
            }
            compare(project.experiments.count, 0, "Looking at the types creates nothing");
        } finally {
            closeEverything();
        }
    }

    // ----- (d): what fills a field and what leaves it alone.

    readonly property var gsas: [["TOF offset", "0"], ["TOF linear", "4321.125"], ["TOF quadratic", "0"]]
    readonly property var nexus: [["TOF offset", "-9.29"], ["TOF linear", "7476.91"], ["TOF quadratic", "-1.54"]]
    readonly property var fills: ({
        "gsas": {kind: "tof", steps: [["data", "stated.gsa", gsas]], angle: 76.25},
        "nexus": {kind: "tof", steps: [["data", "tof_bank.h5", nexus]], angle: 144.845},
        "typed-then-gsas": {kind: "tof", steps: [["type", ["TOF linear", "5000.5"], [["TOF offset", "0"], ["TOF linear", "5000.5"], ["TOF quadratic", "0"]]],
                                                 ["data", "stated.gsa", [["TOF offset", "0"], ["TOF linear", "5000.5"], ["TOF quadratic", "0"]]]]},
        "typed-offset-then-nexus": {kind: "tof", steps: [["type", ["TOF offset", "2.5"], [["TOF offset", "2.5"], ["TOF linear", "7000"], ["TOF quadratic", "0"]]],
                                                         ["data", "tof_bank.h5", [["TOF offset", "2.5"], ["TOF linear", "7476.91"], ["TOF quadratic", "-1.54"]]]]},
        "nexus-then-typed": {kind: "tof", steps: [["data", "tof_bank.h5", nexus],
                                                  ["type", ["TOF linear", "7500.25"], [["TOF offset", "-9.29"], ["TOF linear", "7500.25"], ["TOF quadratic", "-1.54"]]]]},
        "instrument-then-gsas": {kind: "tof", steps: [["instrument", "conversion.instprm", kinds.tof.given], ["data", "stated.gsa", kinds.tof.given]]},
        "gsas-then-instrument": {kind: "tof", steps: [["data", "stated.gsa", gsas], ["instrument", "conversion.instprm", kinds.tof.given]]},
        "wavelength-file": {kind: "cwl", steps: [["instrument", "beam.prm", kinds.cwl.given]]},
        "tube-file": {kind: "xray", steps: [["instrument", "tube.prm", kinds.xray.given]]},
        "typed-wavelength": {kind: "cwl", steps: [["type", ["Wavelength", "1.5473"], [["Wavelength", "1.5473"]]], ["data", "values.xye", [["Wavelength", "1.5473"]]]]}
    })

    function check_fill_data() { return Object.keys(fills).map(tag => ({tag})); }

    function check_fill(data) {
        const {kind, steps, angle} = fills[data.tag];
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds[kind]);
            showsValues(dialog, kinds[kind].start, "Before any file");
            for (const [action, input, values] of steps) {
                if (action === "type")
                    typeValue(dialog, ...input);
                else if (action === "instrument")
                    chooseInstrument(dialog, input);
                else
                    chooseData(dialog, input);
                showsValues(dialog, values, "After " + action + " " + input);
            }
            const experiment = create(project, dialog, 0);
            holdsValues(experiment, steps[steps.length - 1][2], "After Create");
            if (angle)
                fuzzyCompare(experiment.instrument.parameterNamed("setup_twotheta_bank").value, angle, 1e-9,
                             "The experiment has the bank angle its data file states");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- (e): a refused value.

    function check_refused_value() {
        const project = begin(false);
        const before = behind(project);
        const dialog = createDialog();
        try {
            for (const [kind, title, bad, reason, good] of [
                ["cwl", "Wavelength", "0", /above 0/i, "1.5"],
                ["cwl", "Wavelength", "", null, "1.5"],
                ["xray", "Intensity ratio 2/1", "0.5", /second wavelength/i, "0"],
                ["tof", "TOF linear", "0", /above 0/i, "7100"]
            ]) {
                chooseToken(dialog, "radiationProbe", "neutron");
                chooseKind(dialog, kinds[kind]);
                typeValue(dialog, title, bad);
                const what = title + " " + JSON.stringify(bad);
                tryVerify(() => { settle(); return !createButton(dialog).enabled; }, 3000, "Create is off for " + what);
                if (reason) {
                    const drawn = drawnReason(dialog);
                    const text = drawn.find(item => reason.test(item.text));
                    verify(text, "The dialog says why " + what + " is refused: " + JSON.stringify(drawn.map(item => item.text)));
                    const field = valueField(dialog, title);
                    const heading = Render.texts(dialog.contentItem).find(item => item.text === "Data");
                    const y = item => item.mapToItem(dialog.contentItem, 0, 0).y;
                    verify(y(text) >= y(field) + field.height - 1 && y(text) < y(heading), "The reason stands under the fields");
                }
                verify(SettingsProof.key(valueField(dialog, title), Qt.Key_Return), "Return reaches the field");
                settle();
                verify(dialog.opened, "Return creates nothing while a value is refused");
                unchanged(project, before, "With a refused value");
                typeValue(dialog, title, good);
                tryVerify(() => { settle(); return createButton(dialog).enabled; }, 3000, "Create is on again after " + what + " is corrected");
                compare(drawnReason(dialog).map(item => item.text), [], "The reason goes with the refused value");
            }
        } finally {
            closeEverything();
        }
    }

    // ----- (f): the answers, an existing experiment, several banks.

    function check_existing_still_asks() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            let dialog = createDialog();
            const experiment = create(project, dialog, 0);
            verify(experiment.calculationOnly, "The experiment was created without data and with the start value");
            pressSource(sourceRows(openMenu("table"), "data")[0]);
            let chooser;
            tryVerify(() => {
                settle();
                chooser = SettingsProof.projectFileDialogs(pageControl("group.experiments"), false).find(item => item.title.startsWith("Load measured "));
                return !!chooser;
            }, 8000, "Load opens the file chooser");
            verify(SettingsProof.chooseProjectLocation(chooser, input().paths["values.xye"], false), "The chooser takes the measured file");
            const question = openedQuestion("dataLoad.options");
            compare(question.essentials.map(entry => entry.item), ["instrument.setup_wavelength"],
                    "Loading into an experiment that lacks its wavelength still asks for it");
            compare(valueFields(question).map(item => item.shortPrettyName), ["Wavelength"], "The question shows the field");
            answerQuestion(question, "cancel");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_answers_are_kept_data() { return ["kept", "declined"].map(tag => ({tag})); }

    function check_answers_are_kept(data) {
        const declined = data.tag === "declined";
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const dialog = createDialog();
            typeValue(dialog, "Wavelength", "1.5");
            chooseData(dialog, "pattern.xye", declined ? ["excludedRegions", "background", "scale", "copy"] : []);
            const experiment = create(project, dialog, 0);
            compare(experiment.background.count > 0, !declined, "The background is estimated only when its step was kept");
            verify(Session.save() || Session.lastError === "", "The created project is saved: " + Session.lastError);
            tryVerify(() => { settle(); return !project.modified && !project.saving; }, 8000, "The save has ended");
            const text = SettingsProof.text("file://" + project.path, "experiments/" + experiment.name + ".edi");
            compare(/^20\.5\s.*\s1003\s+30\s/m.test(text), !declined, "The project holds the measured rows only when copying them was kept");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_banks() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const before = behind(project);
            const dialog = createDialog();
            chooseKind(dialog, kinds.tof);
            typeValue(dialog, "TOF linear", "7200.5");
            const question = openQuestion(dialog, "banks.gsa");
            const asked = question.essentials.filter(entry => entry.name === "instrument.calib_d_to_tof_linear");
            compare(asked.map(entry => entry.bank), ["bank7"], "Only the bank whose values the dialog does not show is asked for");
            compare(new Set(question.essentials.map(entry => entry.bank)).size, 1, "Nothing is asked for the bank the dialog shows");
            question.checkEssential(asked[0].item, "9100.25");
            answerSteps(question);
            chosen(dialog, "data", "banks.gsa");
            showsValues(dialog, replaced(conversion, ["TOF linear", "7200.5"]), "With a file of two banks");
            unchanged(project, before, "After a file of two banks is chosen");
            pressCreate(dialog);
            tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
            decided(project);
            compare(project.bankLabels.length, 2, "Both banks are in the created experiment");
            for (const [bank, linear] of [[0, 7200.5], [1, 9100.25]]) {
                project.currentBank = bank;
                fuzzyCompare(project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear").value, linear, 1e-9,
                             "Each bank has the value given for it");
            }
            project.undo();
            unchanged(project, before, "After one Undo", ["Redo", "the number of Messages"]);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- (g): a file that is gone or damaged when Create is pressed.

    function check_lost_file_data() {
        const cases = [];
        for (const kind of ["data", "instrument"])
            for (const loss of ["deleted", "damaged"])
                cases.push({tag: kind + "-" + loss, kind, loss});
        return cases;
    }

    function check_lost_file(data) {
        const ask = Preferences.askDataLoadOptions;
        const file = data.tag + (data.kind === "data" ? ".xye" : ".prm");
        try {
            const project = begin(true);
            const before = behind(project);
            const dialog = createDialog();
            if (data.kind === "data")
                chooseData(dialog, file);
            else
                chooseInstrument(dialog, file);
            tryVerify(() => { settle(); return createButton(dialog).enabled; }, 14000, "Create is on with the chosen file");
            if (data.loss === "deleted")
                verify(SettingsProof.remove(input().directory, file), "The chosen file is deleted before Create");
            else
                verify(SettingsProof.write(input().directory, file, "Nothing that can be read.\n"), "The chosen file is damaged before Create");
            pressInWindow(createButton(dialog), "Create");
            const reasons = () => openMessages().concat(dialog.visible ? drawnReason(dialog).map(item => item.text) : []);
            tryVerify(() => { settle(); return reasons().some(text => String(text).includes(file)); }, 8000,
                      "A reason that names the " + data.loss + " file is shown");
            unchanged(project, before, "When the chosen file was " + data.loss, ["the number of Messages"]);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }
}
