// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import PatternPolishAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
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
        Preferences.askDataLoadOptions = true;
        const project = structureProject(lbco);
        if (existing)
            verify(project.createExperiment(), "The project holds an experiment of its own");
        project.title = "Undone";
        project.undo();
        decided(project);
        verify(project.canUndo && project.canRedo && project.modified === existing, "The project has steps to undo and to redo");
        return project;
    }

    function drawnTexts(name) {
        return Probe.objectsNamed(app, name).filter(item => Ui.rendered(item))
            .map(item => Render.texts(item).map(text => text.text));
    }

    // The small window has no pattern, selector or status bar: what they show is only_create_changes' (the whole window).
    function behind(project) {
        const folder = SettingsProof.projectFolderBytes("file://" + project.path);
        verify(Object.keys(folder).length > 0, "The saved project's folder can be read: " + project.path);
        const facts = {
            "the rows of Experiments": [project.experiments.count, project.currentExperimentIndex, drawnTexts("experiments.list")],
            "the number of Messages": Session.loadWarnings.count,
            "Undo": [project.canUndo, project.undoLabel],
            "Redo": [project.canRedo, project.redoLabel],
            "the unsaved mark": project.modified,
            "the project's files": folder
        };
        if (loadGroupsOnly)
            return facts;
        const status = {};
        for (const name of ["project", "structures", "experiments", "parameters", "warnings"])
            status[name] = String(findChild(app, "statusBar." + name).valueText);
        compare(status.warnings, String(facts["the number of Messages"]), "The status bar counts the Messages");
        delete status.warnings;
        const curves = [];
        for (const chart of Probe.objectsNamed(app, "chart").filter(item => Ui.rendered(item)))
            for (const line of PatternProof.series(chart, "chart.series."))
                curves.push([line.name, line.points.filter(point => isFinite(point.y)).map(point => [point.x, point.y])]);
        return Object.assign(facts, {
            "the experiment selector": drawnTexts("mainArea.blocks"),
            "the drawn curves": curves,
            "the counts in the status bar": status
        });
    }

    function unchanged(project, before, when, but = [], asking = false) {
        if (asking) {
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

    // Where a click without effect went: the place in the window, and the items there from the front to the back.
    function clicked(box, at) {
        const place = box.mapToItem(null, at.x, at.y);
        const there = [];
        const visit = item => {
            if (!item.visible)
                return;
            const own = item.mapFromItem(null, place.x, place.y);
            if (item.width > 0 && item.height > 0 && item.contains(own))
                there.unshift(item.objectName || String(item).split("(")[0]);
            Array.from(item.children).sort((first, second) => first.z - second.z).forEach(visit);
        };
        visit(Ui.windowRoot(app));
        return "clicked at " + Math.round(place.x) + ", " + Math.round(place.y) + " in a window of " + app.width + " by " + app.height
            + "; box " + box.width + " by " + box.height + ", enabled " + box.enabled + "; there, front to back: " + there.slice(0, 12).join(", ");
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
            const at = Qt.point(box.leftPadding + box.indicator.width / 2, box.topPadding + box.indicator.height / 2);
            if (box.checked)
                mouseClick(box, at.x, at.y);
            verify(!box.checked, "The choice can be declined: " + step + (box.checked ? "; " + clicked(box, at) : ""));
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
        waitedFor(() => { settle(); return !dialog.visible || drawnReason(dialog).length > 0; }, 14000, "Create ends");
        compare(dialog.visible ? drawnReason(dialog).map(item => item.text) : [], [], "Create is not refused");
        return oneCreated(project, count);
    }

    function createAfterFit(project, dialog, count) {
        // The project takes no edit until the ended fit is written down; Create says so and can be pressed again.
        tryVerify(() => {
            settle();
            if (!dialog.visible)
                return true;
            if (project.newExperimentWaiting || !createButton(dialog).enabled)
                return false;
            pressInWindow(createButton(dialog), "Create");
            settle();
            if (project.newExperimentWaiting)
                return false;
            const reasons = dialog.visible ? drawnReason(dialog).map(item => item.text) : [];
            if (reasons.some(text => !/a fit is running/.test(text)))
                fail("Create is refused only for the fit that just ended, not for: " + reasons);
            return !dialog.visible;
        }, 10000, "Create works again once the fit has ended");
        return oneCreated(project, count);
    }

    function oneCreated(project, count) {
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

    // ----- (a), (b), (f): every step, then Cancel, Escape or Create.

    // Each kind once given up and once created, each way out, and both in a project with and without an experiment.
    function check_collect_data() {
        return [["cwl", "cancel", "first"], ["cwl", "create", "second"], ["xray", "escape", "second"], ["xray", "create", "first"],
                ["tof", "cancel", "second"], ["tof", "create", "first"]]
            .map(([kind, end, project]) => ({tag: [kind, end, project].join("-"), kind, end, existing: project === "second"}));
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
            if (kind.probe)
                verify(!Ui.find(dialog.contentItem, dialog.objectName + ".type.polarisation", true), "Neutron polarisation is hidden for X-rays");
            for (const axis of ["sampleForm", "beamMode", "radiationProbe", "scatteringType", "dimensionality"].concat(kind.probe ? [] : "polarisation"))
                verify(!Ui.experimentTypeField(test, dialog, axis).enabled, "The chosen files fix the type: " + axis);
            unchanged(project, before, "After the data file is chosen and its steps answered");

            if (data.end !== "create") {
                if (data.end === "escape") {
                    takeKeyboard();
                    click(draftField(dialog, "data"));
                    verify(SettingsProof.key(dialog.contentItem, Qt.Key_Escape), "Escape reaches the dialog's window");
                } else
                    pressInWindow(cancelButton(dialog), "Cancel");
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
                {form: "powder", beam: "time-of-flight", fields: conversion, hint: "d-to-TOF conversion"}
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
                const texts = Render.texts(dialog.contentItem);
                // A section's title is bold, and what it is for stands after a middle dot, in the owner's words of 29 December 2026.
                const top = (title, hint = "") => {
                    const item = texts.find(each => each.text.startsWith(`<b>${title}</b>`));
                    verify(item, "The dialog shows the title of the section: " + title);
                    compare(item.text.replace(/<[^>]*>/g, ""), title + (hint === "" ? "" : " · " + hint), "The title is followed by its hint and nothing else");
                    return item.mapToItem(dialog.contentItem, 0, 0).y;
                };
                const places = [top("Type"), top("Instrument", "Load an instrument file, or set the " + type.hint + " here."),
                                draftField(dialog, "instrument").mapToItem(dialog.contentItem, 0, 0).y,
                                valueFields(dialog)[0].mapToItem(dialog.contentItem, 0, 0).y, top("Data", "Load measured data, or leave empty to simulate the pattern.")];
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
    readonly property var typedLinear: [["TOF offset", "0"], ["TOF linear", "5000.5"], ["TOF quadratic", "0"]]
    // A replaced file takes back what it filled: a term the new file does not state is at its start value again. What was
    // typed, before or after a file, and what an instrument file gave stay.
    readonly property var fills: ({
        "file-after-file": {kind: "tof", steps: [["data", "tof_bank.h5", nexus], ["data", "stated.gsa", gsas], ["data", "late.gsa", conversion]]},
        "typed-after-a-file": {kind: "tof", angle: 76.25, steps: [
            ["data", "tof_bank.h5", nexus],
            ["type", ["TOF offset", "2.5"], replaced(nexus, ["TOF offset", "2.5"])],
            ["data", "stated.gsa", replaced(gsas, ["TOF offset", "2.5"])]]},
        "typed-before-a-file": {kind: "tof", angle: 144.845, steps: [
            ["type", ["TOF linear", "5000.5"], typedLinear],
            ["data", "stated.gsa", typedLinear],
            ["data", "tof_bank.h5", replaced(nexus, ["TOF linear", "5000.5"])]]},
        "typed-then-instrument": {kind: "tof", steps: [["type", ["TOF linear", "5000.5"], typedLinear],
                                                       ["instrument", "conversion.instprm", kinds.tof.given]]},
        "instrument-over-data": {kind: "tof", steps: [["data", "stated.gsa", gsas], ["instrument", "conversion.instprm", kinds.tof.given],
                                                      ["data", "stated.gsa", kinds.tof.given]]},
        "tube-then-single-line": {kind: "xray", steps: [["instrument", "tube.prm", kinds.xray.given],
                                                        ["instrument", "beam.cif", [["Wavelength 1", "1.2345"], ["Wavelength 2", ""], ["Intensity ratio 2/1", ""]]]]},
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
                    const heading = Render.texts(dialog.contentItem).find(item => item.text.startsWith("<b>Data</b>"));
                    const y = item => item.mapToItem(dialog.contentItem, 0, 0).y;
                    tryVerify(() => { settle(); return y(text) >= y(field) + field.height - 1 && y(text) < y(heading); }, 3000,
                              "The reason stands under the fields");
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
            saveNow(project);
            const text = SettingsProof.text("file://" + project.path, "experiments/" + experiment.name + ".edi");
            compare(/^20\.5\s.*\s1003\s+32\s/m.test(text), !declined, "The project holds the measured rows only when copying them was kept");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // Banks loaded together stand in order once: without an angle the larger conversion first (edi ADR-0134).
    function banksHold(project, linear, message, tolerance = 1e-6) {
        const names = Object.keys(linear).sort((one, other) => linear[other] - linear[one]);
        compare(project.bankLabels.map(label => /bank\d+$/.exec(label)?.[0] ?? label), names, "The banks stand by their conversion, the larger first");
        names.forEach((name, bank) => {
            project.currentBank = bank;
            fuzzyCompare(project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear").value, linear[name], tolerance, message + ": " + name);
        });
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
            banksHold(project, {bank3: 7200.5, bank7: 9100.25}, "Each bank has the value given for it", 1e-9);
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
            const count = project.experiments.count;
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
            if (data.kind === "instrument") {
                // An instrument file is read when it is chosen, so Create uses what it stated then.
                holdsValues(create(project, dialog, count), kinds.cwl.given, "With the instrument file " + data.loss);
                return;
            }
            pressInWindow(createButton(dialog), "Create");
            waitedFor(() => { settle(); return shownReasons(dialog).some(text => text.includes(file)); }, 8000,
                      "A reason that names the " + data.loss + " file is shown");
            verify(dialog.opened, "Create experiment stays open with its choices");
            unchanged(project, before, "When the chosen file was " + data.loss, ["the number of Messages"]);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- What becomes of the choices: another project, another file, a refusal, a fit.

    function chooseAll(dialog) {
        chooseInstrument(dialog, "beam.prm");
        typeValue(dialog, "Wavelength", "1.25");
        chooseData(dialog, "values.xye");
    }

    function showsAll(dialog, when) {
        verify(dialog.opened, when + ", Create experiment is still open");
        compare(draftField(dialog, "instrument").fullText, sourcePath("beam.prm"), when + ", the instrument file is still chosen");
        compare(draftField(dialog, "data").fullText, sourcePath("values.xye"), when + ", the data file is still chosen");
        showsValues(dialog, [["Wavelength", "1.25"]], when);
    }

    function check_leaves_with_project_data() { return ["closed", "replaced", "tutorial"].map(tag => ({tag})); }

    function check_leaves_with_project(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            let project = begin(true);
            saveNow(project);
            // Messages other cases left in the shared window are not of this project.
            Session.loadWarnings.dismissAll();
            const before = behind(project);
            const saved = "file://" + project.path;
            const other = SettingsProof.copyProject(saved);
            const dialog = createDialog();
            chooseAll(dialog);
            if (data.tag === "closed")
                Session.closeProject();
            else if (data.tag === "replaced")
                verify(Session.openProject(other), "Another project replaces the open one: " + Session.lastError);
            else
                verify(Session.setProjectAside(), "A tutorial sets the project aside: " + Session.lastError);
            tryVerify(() => { settle(); return !dialog.visible; }, 5000, "Create experiment closes with its project");
            if (data.tag === "closed")
                verify(Session.openProject(saved), "The project opens again: " + Session.lastError);
            else if (data.tag === "tutorial")
                verify(Session.restoreProjectSetAside(), "The project comes back after the tutorial: " + Session.lastError);
            project = Session.project;
            showExperiments();
            decided(project);
            if (data.tag === "tutorial")
                unchanged(project, before, "After the tutorial");
            const count = project.experiments.count;
            compare(count, 1, "No choice reached a project");
            const next = startsEmpty("The change of project");
            showsValues(next, wavelength, "In the dialog opened next");
            const experiment = create(project, next, count);
            holdsValues(experiment, wavelength, "In the project open now");
            verify(experiment.calculationOnly && !experiment.instrumentFile, "No file chosen for the earlier project is in the experiment");
        } finally {
            closeEverything();
            if (Session.hasProjectSetAside)
                Session.restoreProjectSetAside();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // Answers what a chosen data file asks; true when the match of the instrument file's banks was asked.
    function answerBanks(dialog, file, sources) {
        let matched = false;
        tryVerify(() => {
            settle();
            const banks = Probe.objectsNamed(app, "instrumentBanks").find(item => item.opened);
            const steps = Probe.objectsNamed(app, "dataLoad.options").find(item => item.opened);
            if (banks) {
                compare(banks.banks.length, sources.length, "The match lists every bank of the data");
                sources.forEach((source, row) => banks.choose(row, source));
                settle();
                pressInWindow(banks.standardButton(Dialog.Ok), "The bank match's OK");
                matched = true;
            } else if (steps) {
                for (const essential of steps.essentials)
                    steps.checkEssential(essential.item, calibration[essential.name]);
                settle();
                pressInWindow(steps.standardButton(Dialog.Ok), "The load question's OK");
            }
            return !banks && !steps && draftField(dialog, "data").fullText === sourcePath(file) && createButton(dialog).enabled;
        }, 20000, "Every question about " + file + " is answered");
        return matched;
    }

    function check_bank_match() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds.tof);
            choose(draftChooser("data"), "banks.gsa", null, accept => accept());
            answerBanks(dialog, "banks.gsa", []);
            choose(draftChooser("instrument"), "three-banks.prm", null, accept => accept());
            const match = openedQuestion("instrumentBanks");
            compare(match.banks.length, 2, "The instrument file is matched to the two banks of the data");
            match.choose(0, 0);
            match.choose(1, 1);
            settle();
            pressInWindow(match.standardButton(Dialog.Ok), "The bank match's OK");
            chosen(dialog, "instrument", "three-banks.prm");
            choose(draftChooser("data"), "other-banks.gsa", null, accept => accept());
            verify(answerBanks(dialog, "other-banks.gsa", [2, 0]), "A match made for other banks is asked again");
            pressCreate(dialog);
            tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
            decided(project);
            // The file's ICONS records: 48235.19, 34622.11 and 13019.87 us/A.
            banksHold(project, {bank4: 13019.87, bank8: 48235.19}, "Each bank has the values matched to it last");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function chooseScan(dialog, selection, off = []) {
        pick("folder", selection);
        const layout = openedQuestion("datasets.choice");
        const scan = findChild(layout.contentItem, "datasets.scan");
        verify(scan?.visible, "The files of the folder can be one experiment with a scan");
        click(scan);
        const copy = findChild(layout.contentItem, "datasets.copy");
        verify(copy?.checked, "The files of the scan are to be copied into the project");
        answerQuestion(layout, "ok");
        answerSteps(openedQuestion("dataLoad.options"), off);
        tryVerify(() => { settle(); return draftField(dialog, "data").text !== "" && createButton(dialog).enabled; }, 14000,
                  "The chosen scan stands in the dialog");
    }

    function check_changed_scan_data() { return ["grown", "deleted", "damaged"].map(tag => ({tag})); }

    // Create loads the files that were shown and answered for: one added later is left out, one gone or changed stops it.
    function check_changed_scan(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const before = behind(project);
            const selection = input().selections[data.tag];
            const dialog = createDialog();
            chooseScan(dialog, selection);
            unchanged(project, before, "After a scan folder is chosen");
            if (data.tag === "grown") {
                verify(SettingsProof.write(selection.folder, "added-2.xye", "21.5 72 1\n22.75 82 1\n25.125 92 1\n"),
                       "The folder gets another pattern before Create");
                pressCreate(dialog);
                waitedFor(() => { settle(); return !dialog.visible || drawnReason(dialog).length > 0; }, 14000, "Create ends");
                compare(dialog.visible ? drawnReason(dialog).map(item => item.text) : [], [], "Create is not refused");
                decided(project);
                compare(openMessages(), [], "Create says nothing of the later file");
                compare(project.experiments.count, 2, "The scan has one row for each file that was shown");
                saveNow(project);
                const saved = Object.keys(SettingsProof.projectFolderBytes("file://" + project.path)).map(name => name.split("/").pop());
                compare(saved.filter(name => /^added-.*\.xye$/.test(name)).sort(), ["added-0.xye", "added-1.xye"],
                        "Create loads the two files that were shown and not the later one");
                return;
            }
            if (data.tag === "deleted")
                verify(SettingsProof.remove(selection.folder, "added-1.xye"), "A file of the scan is deleted before Create");
            else
                verify(SettingsProof.write(selection.folder, "added-1.xye", "Nothing that can be read.\n"), "A file of the scan is changed before Create");
            pressInWindow(createButton(dialog), "Create");
            waitedFor(() => { settle(); return shownReasons(dialog).some(text => text.includes("added-1.xye")); }, 8000,
                      "A reason that names the " + data.tag + " file of the scan is shown");
            verify(dialog.opened, "Create experiment stays open with its choices");
            unchanged(project, before, "When a file of the scan was " + data.tag, ["the number of Messages"]);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    readonly property var refusals: ({
        data: {file: "corrupt.xye", other: "instrument"},
        instrument: {file: "beam.foreign", other: "data"}
    })

    function check_refused_file_data() { return Object.keys(refusals).map(tag => ({tag})); }

    function check_refused_file(data) {
        const {file, other} = refusals[data.tag];
        const project = begin(true);
        const before = behind(project);
        const dialog = createDialog();
        const good = {data: "values.xye", instrument: "beam.prm"};
        // The refused file takes the row of the one chosen before it.
        for (const kind of ["instrument", "data"])
            kind === "data" ? chooseData(dialog, good.data) : chooseInstrument(dialog, good.instrument);
        choose(draftChooser(data.tag), file, null, accept => accept());
        namesRefused(dialog, data.tag, file);
        compare(draftField(dialog, other).fullText, sourcePath(good[other]), "The other file stays chosen");
        unchanged(project, before, "After a refused file");
        // Another file puts Create on again.
        if (data.tag === "data")
            chooseData(dialog, good.data);
        else
            chooseInstrument(dialog, good.instrument);
        tryVerify(() => { settle(); return createButton(dialog).enabled; }, 3000, "Create is on again once another file is chosen");
        compare(drawnReason(dialog).map(item => item.text), [], "The reason goes with the refused file");
        // Cancel forgets a refused file.
        choose(draftChooser(data.tag), file, null, accept => accept());
        namesRefused(dialog, data.tag, file);
        pressInWindow(cancelButton(dialog), "Cancel");
        tryVerify(() => { settle(); return !dialog.visible; }, 5000, "Cancel closes the dialog");
        const next = startsEmpty("Cancel");
        verify(createButton(next).enabled, "The next Create experiment does not wait for the forgotten file");
        compare(drawnReason(next).map(item => item.text), [], "Nor does it show the reason");
        unchanged(project, before, "After Cancel of a refused file");
    }

    // A refused folder is named like a refused file, and a file refused in an earlier dialog does not take its place.
    function check_empty_folder() {
        begin(false);
        const dialog = createDialog();
        choose(draftChooser("data"), "corrupt.xye", null, accept => accept());
        namesRefused(dialog, "data", "corrupt.xye");
        dismissCreate(dialog);
        const next = startsEmpty("Cancel");
        pick("folder", input().selections.none);
        refusedWithReason(next, "a folder without data files");
        compare(draftField(next, "data").fullText, localPath(input().selections.none.folder),
                "The row names the refused folder and not the file refused before it");
        verify(!createButton(next).enabled, "Create is off while a refused folder is named");
        dismissCreate(next);
        verify(createButton(startsEmpty("Cancel")).enabled, "Create does not wait for a folder of an earlier Create experiment");
    }

    // ----- The files of a folder that are left out. Loading into an experiment tells of them at once (LocalFolderLeftOut).

    function check_left_out_data() { return ["create", "cancel"].map(tag => ({tag})); }

    function check_left_out(data) {
        const project = begin(false);
        const before = behind(project);
        const known = Probe.rows(Session.loadWarnings).map(row => row.message);
        const dialog = createDialog();
        pick("folder", input().selections.partly);
        const layout = openedQuestion("datasets.choice");
        const line = findChild(layout.contentItem, "datasets.leftOut");
        verify(line?.visible, "The question says that files were left out");
        verify(/\b2\b/.test(line.text) && !/messages/i.test(line.text),
               "It names their number and does not point to Messages, where nothing is yet: " + line.text);
        unchanged(project, before, "While the question about the folder is open", [], true);
        answerQuestion(layout, "ok");
        answerSteps(openedQuestion("dataLoad.options"));
        tryVerify(() => { settle(); return draftField(dialog, "data").text !== "" && createButton(dialog).enabled; }, 14000,
                  "The files of the folder stand in the dialog");
        unchanged(project, before, "After a folder with files left out is chosen");
        const added = () => Probe.rows(Session.loadWarnings).map(row => row.message).filter(text => !known.includes(text));
        if (data.tag === "cancel") {
            pressInWindow(cancelButton(dialog), "Cancel");
            tryVerify(() => { settle(); return !dialog.visible; }, 5000, "Cancel closes the dialog");
            unchanged(project, before, "After Cancel");
            return;
        }
        pressCreate(dialog);
        tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
        decided(project);
        compare(project.experiments.count, 2, "Create makes the experiments of the two files that can be read");
        const told = added().filter(text => ["empty.xye", "log.xye"].some(name => text.includes(name)));
        compare(told.length, 1, "With Create one message tells of the files left out: " + JSON.stringify(added()));
        verify(["empty.xye", "log.xye"].every(name => told[0].includes(name)), "The message names each file left out: " + told[0]);
    }

    // An entry of the database that can be read is collected like a file.
    function check_database_entry() {
        const project = begin(false);
        const before = behind(project);
        const dialog = createDialog();
        const chooser = findChild(pageItem(), "onlineLoad");
        pressSource(sourceRows(openMenu("create-data"), "data", true)[2]);
        onlineDialog = chooser;
        tryVerify(() => { settle(); return chooser.opened && !renderedLoadMenu?.visible; }, 8000, "The database chooser opens over Create");
        takeKeyboard();
        searchFor("lbco-hrpt-xye");
        result("lbco-hrpt-xye", "Data");
        loadResult(0);
        answerSteps(openedQuestion("dataLoad.options"));
        tryVerify(() => { settle(); return !chooser.visible && draftField(dialog, "data").text !== ""; }, 14000,
                  "The chosen entry stands in Create experiment");
        unchanged(project, before, "After a database entry is chosen");
        const experiment = create(project, dialog, 0);
        verify(!experiment.calculationOnly, "The experiment holds the entry's data");
        project.undo();
        unchanged(project, before, "After one Undo", ["Redo", "the number of Messages"]);
    }

    function check_web_address() {
        const project = begin(false);
        const before = behind(project);
        const dialog = createDialog();
        const chooser = findChild(pageItem(), "webAddress");
        pressSource(sourceRows(openMenu("create-data"), "data", true)[3]);
        tryVerify(() => { settle(); return chooser.opened && !renderedLoadMenu?.visible; }, 8000, "The web address chooser opens over Create");
        const field = findChild(chooser.contentItem, "webAddress.address");
        field.text = input().address;
        click(findChild(chooser, "webAddress.ok"));
        answerSteps(openedQuestion("dataLoad.options"));
        tryVerify(() => { settle(); return !chooser.visible && createButton(dialog).enabled && draftField(dialog, "data").text !== ""; }, 14000,
                  "The downloaded file stands in Create experiment");
        verify(draftField(dialog, "data").text.includes("web-pattern.xye"), "The data row names the file of the address");
        unchanged(project, before, "After a web address is chosen");
        const experiment = create(project, dialog, 0);
        verify(!experiment.calculationOnly, "The experiment holds the data of the address");
        project.undo();
        unchanged(project, before, "After one Undo", ["Redo", "the number of Messages"]);
    }

    function check_undo_name() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(true);
            verify(project.createExperiment(), "The project holds a second experiment");
            decided(project);
            project.currentExperimentIndex = 0;
            const dialog = createDialog();
            chooseAll(dialog);
            create(project, dialog, 2);
            compare(project.currentExperimentIndex, 2, "Create shows the new experiment");
            compare(project.undoLabel, "Create experiment", "Undo is named after what it takes back");
            project.undo();
            decided(project);
            compare(project.experiments.count, 2, "One Undo takes the experiment and its files away");
            compare(project.currentExperimentIndex, 0, "Undo shows the experiment that was shown before Create");
            compare(project.redoLabel, "Create experiment", "Redo is named the same");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_refused_calculation_data() { return ["linked", "copied-scan"].map(tag => ({tag})); }

    // offset.prm moves every point of these patterns below zero, so the calculation refuses them after they were read.
    function check_refused_calculation(data) {
        const ask = Preferences.askDataLoadOptions;
        const steps = ["excludedRegions", "background", "scale"];
        try {
            const project = begin(false);
            const before = behind(project);
            const kept = project.includeDataOnSave;
            const dialog = createDialog();
            chooseInstrument(dialog, "offset.prm");
            if (data.tag === "linked")
                chooseData(dialog, "low-angle.xye", steps.concat("copy"));
            else
                chooseScan(dialog, input().selections.shifted, steps);
            pressInWindow(createButton(dialog), "Create");
            waitedFor(() => { settle(); return shownReasons(dialog).length > 0; }, 14000, "Create says why the pattern cannot be calculated");
            verify(dialog.opened, "Create experiment stays open after the refusal");
            unchanged(project, before, "After a refused calculation", ["the number of Messages"]);
            compare(project.includeDataOnSave, kept, "A refused calculation leaves the choice to copy or link data");
            closeMessages();
            pressInWindow(cancelButton(dialog), "Cancel");
            tryVerify(() => { settle(); return !dialog.visible; }, 5000, "Cancel closes the dialog");
            unchanged(project, before, "After Cancel of a refused calculation", ["the number of Messages"]);
            compare(project.includeDataOnSave, kept, "Cancel leaves the choice to copy or link data");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // The project's bank reads its data through a link: what a save does with it follows includeDataOnSave.
    function check_refused_link_data() { return ["default", "explicit", "earlier-link"].map(tag => ({tag})); }

    function check_refused_link(data) {
        const ask = Preferences.askDataLoadOptions;
        const steps = ["excludedRegions", "background", "scale", "copy"];
        try {
            app.width = 1280;
            app.height = 800;
            Preferences.askDataLoadOptions = true;
            verify(Session.openProject(input().linked[data.tag]), "The project with a linked bank opens: " + Session.lastError);
            const project = Session.project;
            showExperiments();
            decided(project);
            if (data.tag === "explicit") {
                project.includeDataOnSave = "linked";
                project.includeDataOnSave = "all";
            } else if (data.tag === "earlier-link")
                MeasuredLoad.run(this, app, project, () => {
                    project.askReplacing(project.currentExperiment, () => project.loadDataInto(project.currentExperiment, input().paths["earlier.xye"]));
                    answerQuestion(openedQuestion("datasets.replaceData"), "ok");
                }, {uncheck: steps});
            decided(project);
            const mode = data.tag === "earlier-link" ? "linked" : "all";
            compare(project.includeDataOnSave, mode, "The project starts with the intended choice");
            const dialog = createDialog();
            chooseInstrument(dialog, "offset.prm");
            chooseData(dialog, "low-angle.xye", steps);
            pressInWindow(createButton(dialog), "Create");
            waitedFor(() => { settle(); return shownReasons(dialog).length > 0; }, 14000, "Create says why the pattern cannot be calculated");
            compare(project.includeDataOnSave, mode, "The refused link leaves the choice");
            closeEverything();
            decided(project);
            const target = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved");
            verify(Session.saveProjectAs(target, false, false), "The project is saved: " + Session.lastError);
            tryVerify(() => { settle(); return !project.modified && !project.saving; }, 8000, "The save has ended");
            const text = SettingsProof.text(target, "experiments/bank.edi");
            const linked = data.tag === "earlier-link";
            compare(text.includes("_data_source.path"), linked, "The saved bank keeps its link only where links were chosen");
            compare(/^40\s.*\s501\s/m.test(text), !linked, "Otherwise it holds the counts of its own file");
            compare(text.includes("earlier.xye"), linked, "An earlier link is still the bank's");
            const files = Object.keys(SettingsProof.projectFolderBytes(target));
            verify(files.includes("experiments/bank.edi"), "The saved project's files can be listed: " + files);
            for (const file of files)
                verify(!file.includes("low-angle") && !(file.endsWith(".edi") && SettingsProof.text(target, file).includes("low-angle")),
                       "Nothing of the refused file is saved: " + file);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- What Create takes from the project as it is then, and which value stays.

    function check_changed_behind_data() { return ["added", "gone"].map(tag => ({tag})); }

    function check_changed_behind(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const second = () => verify(project.loadStructure(input().paths["second-phase.cif"]), "A second structure is loaded: " + Session.lastError);
            if (data.tag === "gone")
                second();
            decided(project);
            const dialog = createDialog();
            chooseData(dialog, "values.xye");
            let taken = "";
            if (data.tag === "gone")
                project.undo();
            else {
                second();
                decided(project);
                verify(project.createExperiment(), "Another experiment is created while the dialog is open");
                taken = project.currentExperiment.name;
            }
            decided(project);
            const count = project.experiments.count;
            compare(project.structures.count, data.tag === "gone" ? 1 : 2, "The structures changed behind the open dialog");
            verify(dialog.opened, "Create experiment stays open meanwhile");
            const experiment = create(project, dialog, count);
            verify(experiment.name !== taken, "The new experiment does not take the name of the one added meanwhile: " + taken);
            compare(Probe.rows(experiment.linkedStructures).map(row => row.structureId).sort(), data.tag === "gone" ? ["lbco"] : ["lbco", "second-phase"],
                    "The new experiment has the structures the project has at Create");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_refused_leaves_no_value_data() { return ["data", "instrument"].map(tag => ({tag})); }

    function check_refused_leaves_no_value(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds.tof);
            if (data.tag === "data")
                chooseData(dialog, "tof_bank.h5");
            else
                chooseInstrument(dialog, "conversion.instprm");
            typeValue(dialog, "TOF offset", "2.5");
            showsValues(dialog, replaced(data.tag === "data" ? nexus : kinds.tof.given, ["TOF offset", "2.5"]), "With the first file");
            choose(draftChooser(data.tag), refusals[data.tag].file, null, accept => accept());
            namesRefused(dialog, data.tag, refusals[data.tag].file);
            showsValues(dialog, replaced(conversion, ["TOF offset", "2.5"]), "After the refused file");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_emptied_line_data() { return ["without-data", "with-data"].map(tag => ({tag})); }

    // tube.prm states a second line and its ratio; emptied by the user, they are not in the experiment made.
    function check_emptied_line(data) {
        const ask = Preferences.askDataLoadOptions;
        const one = [["Wavelength 1", "1.5405"], ["Wavelength 2", ""], ["Intensity ratio 2/1", ""]];
        try {
            const project = begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds.xray);
            chooseInstrument(dialog, "tube.prm");
            showsValues(dialog, kinds.xray.given, "With the instrument file");
            typeValue(dialog, "Wavelength 2", "");
            typeValue(dialog, "Intensity ratio 2/1", "");
            if (data.tag === "with-data")
                chooseData(dialog, "values.xye");
            showsValues(dialog, one, "After the second line is emptied");
            holdsValues(create(project, dialog, 0), one, "Created " + data.tag);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // What the user typed or emptied holds for every experiment Create makes; the rest comes from the instrument file.
    readonly property var editedLines: ({
        changed: {typed: [["Wavelength 1", "1.5473"]]},
        cleared: {typed: [["Wavelength 2", ""], ["Intensity ratio 2/1", ""]]},
        untouched: {typed: []}
    })

    function check_fields_of_every_file_data() { return Object.keys(editedLines).map(tag => ({tag})); }

    function check_fields_of_every_file(data) {
        const ask = Preferences.askDataLoadOptions;
        const typed = editedLines[data.tag].typed;
        const meant = kinds.xray.given.map(([title, value]) => typed.find(([name]) => name === title) ?? [title, value]);
        try {
            const project = begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds.xray);
            chooseInstrument(dialog, "tube.prm");
            pick("files", input().selections.three);
            answerQuestion(openedQuestion("datasets.choice"), "ok");
            const match = openedQuestion("instrumentBanks");
            compare(match.banks.length, 3, "The instrument file is matched to each of the three files");
            match.banks.forEach((_, row) => match.choose(row, 0));
            settle();
            pressInWindow(match.standardButton(Dialog.Ok), "The bank match's OK");
            answerSteps(openedQuestion("dataLoad.options"));
            tryVerify(() => { settle(); return draftField(dialog, "data").fullText.startsWith("3 files"); }, 14000, "The dialog shows the three chosen files");
            for (const [title, value] of typed)
                typeValue(dialog, title, value);
            showsValues(dialog, meant, "Before Create");
            pressCreate(dialog);
            tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
            decided(project);
            const rows = Probe.rows(project.experiments).map(row => row.experiment);
            compare(rows.length, 3, "Three files give three experiments");
            rows.forEach((experiment, at) => holdsValues(experiment, meant, "In experiment " + (at + 1) + " of three"));
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_patterns_state_values_data() { return ["two-files", "one-file"].map(tag => ({tag})); }

    // Each pattern states its own two lines: a typed one holds for both, the other stays each pattern's own.
    function check_patterns_state_values(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds.xray);
            pick("files", input().selections[data.tag]);
            if (data.tag === "two-files")
                answerQuestion(openedQuestion("datasets.choice"), "ok");
            answerSteps(openedQuestion("dataLoad.options"));
            tryVerify(() => { settle(); return createButton(dialog).enabled; }, 14000, "Create is on with the chosen data");
            showsValues(dialog, [["Wavelength 1", "1.5406"], ["Wavelength 2", "1.5444"], ["Intensity ratio 2/1", "0.5"]], "With the first pattern's lines");
            typeValue(dialog, "Wavelength 1", "1.5473");
            pressCreate(dialog);
            tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
            decided(project);
            const rows = Probe.rows(project.experiments).map(row => row.experiment);
            compare(rows.length, 2, "Two patterns give two experiments");
            ["1.5444", "1.5461"].forEach((second, at) =>
                holdsValues(rows[at], [["Wavelength 1", "1.5473"], ["Wavelength 2", second]], "In the experiment of pattern " + (at + 1)));
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // three-banks.prm states 48235.19, 34622.11 and 13019.87 us/A; `sources` are the file's banks for the two of the data.
    readonly property var bankOrders: ({
        "every-bank": {sources: [0, 1], linear: [48235.19, 34622.11]},
        "first-bank-only": {sources: [2, -1], linear: [13019.87, 9100.25]},
        "second-bank-only": {sources: [-1, 1], linear: [7200.5, 34622.11]},
        "before-the-data": {sources: [1, 0], linear: [34622.11, 48235.19]}
    })

    function check_bank_order_data() { return Object.keys(bankOrders).map(tag => ({tag})); }

    function check_bank_order(data) {
        const {sources, linear} = bankOrders[data.tag];
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const dialog = createDialog();
            chooseKind(dialog, kinds.tof);
            if (data.tag === "before-the-data") {
                choose(draftChooser("instrument"), "three-banks.prm", null, accept => accept());
                // Without data there is one bank to fill; the file's third one is chosen for it.
                const one = openedQuestion("instrumentBanks");
                compare(one.banks.length, 1, "Before any data the file fills the one bank there is");
                one.choose(0, 2);
                settle();
                pressInWindow(one.standardButton(Dialog.Ok), "The bank match's OK");
                chosen(dialog, "instrument", "three-banks.prm");
                fuzzyCompare(Number(valueField(dialog, "TOF linear").text), 13019.87, 1e-6, "The dialog shows the chosen bank's value");
                choose(draftChooser("data"), "banks.gsa", null, accept => accept());
                verify(answerBanks(dialog, "banks.gsa", sources), "The file's banks are matched once the data say which there are");
            } else {
                typeValue(dialog, "TOF linear", "7200.5");
                const question = openQuestion(dialog, "banks.gsa");
                question.checkEssential(question.essentials.find(entry => entry.name === "instrument.calib_d_to_tof_linear").item, "9100.25");
                answerSteps(question);
                chosen(dialog, "data", "banks.gsa");
                choose(draftChooser("instrument"), "three-banks.prm", null, accept => accept());
                const match = openedQuestion("instrumentBanks");
                sources.forEach((source, row) => match.choose(row, source));
                settle();
                pressInWindow(match.standardButton(Dialog.Ok), "The bank match's OK");
                chosen(dialog, "instrument", "three-banks.prm");
                fuzzyCompare(Number(valueField(dialog, "TOF linear").text), linear[0], 1e-6,
                             "The dialog shows the first bank's value: the file's where it is matched, else the typed one");
            }
            pressCreate(dialog);
            waitedFor(() => { settle(); return !dialog.visible || drawnReason(dialog).length > 0; }, 14000, "Create ends");
            compare(dialog.visible ? drawnReason(dialog).map(item => item.text) : [], [], "Create is not refused");
            decided(project);
            banksHold(project, {bank3: linear[0], bank7: linear[1]}, "A later instrument file gives each bank it states its value, and the others keep theirs");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_other_project_kind_data() { return ["scan", "joint"].map(tag => ({tag})); }

    // Undo and Redo work behind the dialog, so the project can become a scan or a joint one after the question was answered.
    function check_other_project_kind(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            if (data.tag === "scan") {
                const first = createDialog();
                chooseScan(first, input().selections.becomes);
                pressCreate(first);
                tryVerify(() => { settle(); return !first.visible; }, 14000, "The scan is created");
            } else {
                for (const count of [1, 2])
                    verify(project.createExperiment(), "The project gets an experiment for its joint fit: " + count);
                decided(project);
                project.analysis.fittingMode = "joint";
            }
            decided(project);
            const facts = () => [project.experiments.count, project.scan, project.analysis.fittingMode];
            const meant = facts();
            compare(data.tag === "scan" ? meant[1] : meant[2] === "joint", true, "The project was a " + data.tag + " one: " + meant);
            let steps = 0;
            for (; project.experiments.count > 0; ++steps) {
                project.undo();
                decided(project);
            }
            const dialog = createDialog();
            if (data.tag === "scan")
                chooseData(dialog, "values.xye");
            else
                chooseScan(dialog, input().selections.three);
            for (; steps > 0; --steps) {
                project.redo();
                decided(project);
            }
            compare(facts(), meant, "Redo makes the project a " + data.tag + " one again behind the dialog");
            if (createButton(dialog).enabled)
                pressInWindow(createButton(dialog), "Create");
            const asking = () => ["datasets.choice", "dataLoad.options"].some(name => Probe.objectsNamed(app, name).some(item => item.opened));
            waitedFor(() => { settle(); return asking() || shownReasons(dialog).length > 0 || !dialog.visible; }, 14000, "Create ends, asks or says why not");
            verify(dialog.opened, "Create stops or asks when the project became a " + data.tag + " one after the answer: " + facts());
            compare(facts(), meant, "The project stays a " + data.tag + " one");
            if (data.tag === "joint" && !asking())
                verify(shownReasons(dialog).some(text => /\bholds 2\b/.test(text)),
                       "The reason counts the two experiments the user sees: " + shownReasons(dialog));
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // The record of the last fit as Analysis writes it: the results table goes on showing a fit whose record is gone.
    function fitRecord(project) {
        return project.analysis.text.text.split("\n").filter(line => line.startsWith("_fit_result.")).join("\n");
    }

    // One measured experiment and the recorded fit of its wavelength.
    function beginFitted() {
        const project = begin(false);
        const first = createDialog();
        chooseData(first, "pattern.xye", ["excludedRegions", "background"]);
        create(project, first, 0);
        project.currentExperiment.instrument.parameterNamed("setup_wavelength").free = true;
        project.analysis.maxIterations = 1;
        decided(project);
        const empty = fitRecord(project);
        project.fit.start();
        tryVerify(() => { settle(); return project.canUndo && project.undoLabel === "Fit" && !project.fit.running; }, 25000, "The fit ends as one step");
        decided(project);
        verify(fitRecord(project) !== empty, "The project records its fit");
        return project;
    }

    function check_marks_after_undo_data() { return ["fit", "link"].map(tag => ({tag})); }

    function check_marks_after_undo(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const fitted = data.tag === "fit";
            const project = fitted ? beginFitted() : begin(false);
            const count = project.experiments.count;
            const record = () => fitRecord(project);
            const before = fitted ? record() : project.includeDataOnSave;
            const dialog = createDialog();
            chooseData(dialog, "values.xye", ["excludedRegions", "background", "scale"].concat(fitted ? [] : ["copy"]));
            createAfterFit(project, dialog, count);
            if (!fitted)
                compare(project.includeDataOnSave, "linked", "The new experiment's data stay a link");
            project.undo();
            decided(project);
            compare(project.experiments.count, count, "One Undo takes the experiment away");
            compare(fitted ? record() : project.includeDataOnSave, before,
                    fitted ? "Undo puts the record of the fit back" : "Undo puts the choice to copy or link data back");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // What the user has of a fit: its record, the agreement it reached and the uncertainty of every parameter. The status
    // bar also shows the agreement it started from, only until the next change.
    function fitFacts(project) {
        const known = {};
        for (const row of Probe.rows(project.parameters)) {
            const parameter = row.parameter;
            if (parameter.hasUncertainty)
                known[parameter.path] = [parameter.value, parameter.uncertainty];
        }
        return {"the record": fitRecord(project), "the agreement": project.fit.goodnessOfFit.split("→").pop().trim(), "the uncertainties": known};
    }

    function sameFit(project, before, when) {
        const now = fitFacts(project);
        for (const part of Object.keys(before))
            compare(JSON.stringify(now[part]), JSON.stringify(before[part]), when + ", the fit keeps " + part);
    }

    // The files that hold the model and its fit; project.edi also holds the time of the save.
    function modelFiles(project) {
        const files = SettingsProof.projectFolderBytes("file://" + project.path);
        const names = Object.keys(files).filter(name => /(analysis|experiments|structures)\/.*\.edi$/.test(name)).sort();
        verify(names.some(name => name.endsWith("analysis.edi")), "The saved project has its analysis file: " + names);
        return names.map(name => [name, String(files[name])]);
    }

    function check_undo_keeps_fit_data() { return ["one-file", "two-files"].map(tag => ({tag})); }

    // Create with one file clears the fit and with several keeps it; Undo leads back to the fitted project either way.
    function check_undo_keeps_fit(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const several = data.tag === "two-files";
            const project = beginFitted();
            // The project takes no save until the ended fit is written down.
            tryVerify(() => { settle(); return Session.save() || Session.lastError === ""; }, 10000, "The fitted project can be saved");
            saveNow(project);
            const before = fitFacts(project);
            const files = modelFiles(project);
            verify(before["the agreement"] !== "" && Object.keys(before["the uncertainties"]).length > 0,
                   "The fit has an agreement and an uncertainty: " + JSON.stringify(before));
            const dialog = createDialog();
            if (several) {
                typeValue(dialog, "Wavelength", "1.5473");
                pick("files", Object.assign({}, input().selections.three, {files: input().selections.three.files.slice(0, 2)}));
                answerQuestion(openedQuestion("datasets.choice"), "ok");
                answerSteps(openedQuestion("dataLoad.options"));
                tryVerify(() => { settle(); return draftField(dialog, "data").fullText.startsWith("2 files"); }, 14000, "The dialog shows the two chosen files");
                pressCreate(dialog);
                tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
                decided(project);
                compare(project.experiments.count, 3, "Create adds an experiment for each file");
            } else {
                chooseData(dialog, "values.xye", ["excludedRegions", "background", "scale"]);
                createAfterFit(project, dialog, 1);
            }
            compare(fitRecord(project) === before["the record"], several, "Create keeps the record of the fit only beside several new files");
            project.undo();
            decided(project);
            compare(project.experiments.count, 1, "One Undo takes the new experiments away");
            sameFit(project, before, "After Undo");
            project.redo();
            decided(project);
            compare(project.experiments.count, several ? 3 : 2, "Redo brings the new experiments back");
            compare(fitRecord(project) === before["the record"], several, "Redo leads to the record that Create left");
            saveNow(project);
            project.undo();
            decided(project);
            sameFit(project, before, "After Redo and Undo");
            // The save in between makes this one write the project again.
            verify(project.modified, "The project differs from the saved one after Undo");
            saveNow(project);
            compare(JSON.stringify(modelFiles(project)), JSON.stringify(files), "The save after Undo writes the fitted project as it was before Create");
            const saved = "file://" + project.path;
            verify(Session.openProject(SettingsProof.copyProject(saved)), "The saved project opens: " + Session.lastError);
            decided(Session.project);
            compare(fitRecord(Session.project), before["the record"], "The opened project has the record of the fit");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- A project that can be fitted behind the dialog.

    function beginMeasured() {
        app.width = 1280;
        app.height = 800;
        Preferences.askDataLoadOptions = true;
        const source = FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt");
        verify(Session.openProject(SettingsProof.copyProject(source)), "The measured project opens: " + Session.lastError);
        const project = Session.project;
        project.analysis.maxIterations = 1;
        showExperiments();
        decided(project);
        return project;
    }

    function check_create_during_fit() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = beginMeasured();
            const count = project.experiments.count;
            const dialog = createDialog();
            chooseAll(dialog);
            // The fit waits behind the held worker, so it is running for as long as the test needs.
            verify(SettingsProof.holdWorker(project), "The project's worker is held");
            project.fit.start();
            tryVerify(() => { settle(); return project.fit.running; }, 5000, "A fit is running behind the dialog");
            if (createButton(dialog).enabled)
                pressInWindow(createButton(dialog), "Create");
            waitedFor(() => { settle(); return shownReasons(dialog).some(text => /fit/i.test(text)); }, 5000,
                      "Create says that a fit is running");
            showsAll(dialog, "While the fit runs");
            compare(project.experiments.count, count, "Nothing is created while the fit runs");
            verify(project.fit.running, "The fit goes on");
        } finally {
            SettingsProof.releaseWorker();
            if (Session.project.fit.running)
                Session.project.fit.cancel();
            tryVerify(() => { settle(); return !Session.project.fit.running; }, 20000, "The fit ends");
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_project_stays_usable() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = beginMeasured();
            const count = project.experiments.count;
            const title = project.title;
            const dialog = createDialog();
            chooseAll(dialog);
            project.title = "Changed behind the dialog";
            decided(project);
            verify(project.canUndo, "An edit behind the dialog can be undone while it is open");
            project.undo();
            decided(project);
            compare(project.title, title, "Undo takes back the edit and nothing of the dialog");
            showsAll(dialog, "After Undo");
            project.redo();
            decided(project);
            compare(project.title, "Changed behind the dialog", "Redo works while the dialog is open");
            saveNow(project);
            compare(Object.keys(SettingsProof.projectFolderBytes("file://" + project.path)).filter(name => /^experiments\/.*\.edi$/.test(name)).length,
                    count, "The saved project holds no experiment of the dialog");
            showsAll(dialog, "After Save");
            project.fit.start();
            tryVerify(() => { settle(); return project.fit.running || project.canUndo && project.undoLabel === "Fit"; }, 5000,
                      "A fit starts while the dialog is open");
            tryVerify(() => { settle(); return !project.fit.running; }, 25000, "The fit ends");
            decided(project);
            compare(project.experiments.count, count, "The fit adds no experiment of the dialog");
            showsAll(dialog, "After a fit");
            holdsValues(createAfterFit(project, dialog, count), [["Wavelength", "1.25"]], "After Create");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    function check_type_dialog() {
        const project = begin(true);
        const before = behind(project);
        const dialog = Ui.openExperimentType(test, Probe, app, 0, settle);
        compare(valueFields(dialog).length, 0, "Type of an experiment shows no value field");
        pressInWindow(Ui.dialogButton(dialog, "experiments.typeDialog.ok"), "OK of Type");
        tryVerify(() => { settle(); return !dialog.visible; }, 5000, "OK closes Type");
        unchanged(project, before, "After OK of Type");
    }

    // The project of two measured experiments with a joint fit. Several files chosen in Create leave its fitting mode
    // and the record of its fit as the same files loaded into an experiment without data do.
    function check_files_into_joint_data() { return ["load-data", "create"].map(tag => ({tag})); }

    function check_files_into_joint(data) {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const load = files => {
                pick("files", {folder: input().directory, files});
                answerQuestion(openedQuestion("datasets.choice"), "ok");
                answerSteps(openedQuestion("dataLoad.options"));
            };
            let dialog = createDialog();
            load(["pattern.xye", "second.xye"].map(file => input().paths[file]));
            pressCreate(dialog);
            tryVerify(() => { settle(); return project.experiments.count === 2; }, 14000, "The project has two measured experiments");
            project.analysis.fittingMode = "joint";
            project.currentExperiment.instrument.parameterNamed("setup_wavelength").free = true;
            project.analysis.maxIterations = 1;
            decided(project);
            compare(fitRecord(project), "", "There is no record before the fit");
            project.fit.start();
            tryVerify(() => { settle(); return project.canUndo && project.undoLabel === "Fit" && !project.fit.running; }, 25000, "The joint fit ends as one step");
            decided(project);
            const fitted = fitRecord(project);
            verify(fitted !== "", "Analysis writes the record of the joint fit");
            if (data.tag === "create") {
                dialog = createDialog();
                pick("files", input().selections.grown);
            } else {
                dialog = null;
                // The project takes no edit until the ended fit is written down.
                waitedFor(() => { settle(); return project.createExperiment(); }, 10000, "An experiment without data is added after the fit");
                pressSource(sourceRows(openMenu("table", 2), "data")[0]);
                submitChoice(pageControl("group.experiments"), "files", input().selections.grown);
            }
            answerQuestion(openedQuestion("datasets.choice"), "ok");
            answerSteps(openedQuestion("dataLoad.options"));
            if (dialog)
                pressCreate(dialog);
            const count = dialog ? 4 : 5;
            tryVerify(() => { settle(); return project.experiments.count === count; }, 14000, "Each of the files gives one experiment");
            decided(project);
            compare(project.analysis.fittingMode, "single", "Analysis starts in Single after a load");
            compare(fitRecord(project), fitted, "The record of the fit stays");
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }

    // ----- Two proposals, each easy to take back: the place of a file's reason, and what several files become.

    function check_reason_place_data() { return Object.keys(refusals).map(tag => ({tag})); }

    function check_reason_place(data) {
        const project = begin(false);
        const dialog = createDialog();
        try {
            choose(draftChooser(data.tag), refusals[data.tag].file, null, accept => accept());
            const y = item => item.mapToItem(dialog.contentItem, 0, 0).y;
            const field = draftField(dialog, data.tag);
            const below = () => drawnReason(dialog).filter(item => y(item) >= y(field) + field.height - 1 && y(item) < y(field) + 2.5 * field.height);
            tryVerify(() => { settle(); return below().length === 1; }, 8000, "The reason stands in red directly under the refused file's row");
            compare(drawnReason(dialog).length, 1, "The reason is drawn once");
            const reason = below()[0].text;
            verify(reason.startsWith("The file "), "The reason calls the chosen file \"The file\": " + reason);
            verify(!reason.includes("/") && !reason.includes(refusals[data.tag].file.split("/").pop()), "The reason does not repeat the path the row shows: " + reason);
            compare(openMessages(), [], "No message opens over the dialog");
            if (data.tag === "instrument")
                chooseInstrument(dialog, "beam.prm");
            else
                chooseData(dialog, "values.xye");
            compare(drawnReason(dialog).map(item => item.text), [], "The reason goes when a good file is chosen");
            compare(project.experiments.count, 0, "Nothing is created");
        } finally {
            closeEverything();
        }
    }

    function check_three_files() {
        const ask = Preferences.askDataLoadOptions;
        try {
            const project = begin(false);
            const before = behind(project);
            const selection = input().selections.three;
            const dialog = createDialog();
            typeValue(dialog, "Wavelength", "1.5473");
            pick("files", selection);
            const layout = openedQuestion("datasets.choice");
            verify(findChild(layout.contentItem, "datasets.separate").checked, "Three files are separate experiments unless told otherwise");
            answerQuestion(layout, "ok");
            answerSteps(openedQuestion("dataLoad.options"));
            tryVerify(() => { settle(); return draftField(dialog, "data").fullText.startsWith("3 files"); }, 14000, "The dialog shows the three chosen files");
            unchanged(project, before, "After three files are chosen");
            pressCreate(dialog);
            tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create closes the dialog");
            decided(project);
            const rows = Probe.rows(project.experiments).map(row => row.experiment);
            compare(rows.map(experiment => experiment.dataFile.split("/").pop()).sort(), selection.files.map(file => file.split("/").pop()).sort(),
                    "Three files give three experiments and no empty one");
            for (const experiment of rows)
                holdsValues(experiment, [["Wavelength", "1.5473"]], "In each experiment");
            project.undo();
            unchanged(project, before, "After one Undo", ["Redo", "the number of Messages"]);
        } finally {
            closeEverything();
            Preferences.askDataLoadOptions = ask;
        }
    }
}
