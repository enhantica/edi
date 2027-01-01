// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtTest
import edi.app
import EdiAcceptance 1.0
import OnboardingAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "MeasuredLoad.js" as MeasuredLoad
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "TooltipSettings.js" as TooltipSettings

OnlineLoadSession {
    readonly property var experimentPage: ({page: AppState.Page.Experiment, group: "experiments"})

    property string previousTips: ""

    // The saved project most cases begin from: one structure and no experiment. A case that takes back what it did
    // hands it on; after any other, the next case opens a new one.
    property var ground: null
    property var messageDialogs: null

    function cleanup() {
        if (previousTips !== "") {
            TooltipSettings.setLevel(Preferences, previousTips);
            previousTips = "";
        }
        if (renderedLoadMenu?.visible)
            renderedLoadMenu.close();
        closeEverything();
        for (const folder of [false, true])
            for (const chooser of SettingsProof.projectFileDialogs(app, folder))
                chooser.reject();
        cleanupOnlineControls();
    }

    // Declines every open dialog of these names, in this order.
    function closeOpen(names) {
        const open = Array.from(Probe.visiblePopups(app));
        for (const name of names)
            for (const dialog of open.filter(item => item?.objectName === name && item.visible))
                dialog.reject();
        settle();
    }

    function closeEverything() {
        closeOpen(["instrumentBanks", "datasets.choice", "datasets.fileSeries", "datasets.replaceScan", "datasets.replaceData",
                   "dataLoad.options", "experiments.createDialog"]);
        closeMessages();
    }

    function showExperiments() {
        // A page is built in slices of a few milliseconds, so it gets many before its controls are looked for.
        AppState.open(experimentPage.page);
        for (let slice = 0; slice < 40; ++slice)
            OnboardingProbe.incubate(app);
        openPage(experimentPage);
        if (loadGroupsOnly) {
            app.activeGroup.pageShown = true;
            app.activeGroup.width = 920;
            settle();
        }
    }

    function structureProject(structure) {
        app.width = 1280;
        app.height = 800;
        if (ground?.structure !== String(structure) || !returned(Session.project)) {
            ground = null;
            resetProject(false);
            const project = Session.project;
            verify(project.loadStructure(structure), "The ordinary structure reader opens the authored structure");
            showExperiments();
            decided(project);
            saveNow(project);
            ground = {structure: String(structure), path: project.path, title: project.title, copy: project.includeDataOnSave};
        }
        const project = Session.project;
        for (const [axis, token] of [["sampleForm", "powder"], ["beamMode", "constant wavelength"], ["radiationProbe", "neutron"]])
            project.setNewExperimentType(axis, token);
        compare([project.structures.count, project.experiments.count, project.modified], [1, 0, false],
                "A case begins with one saved structure and no experiment");
        return project;
    }

    function returned(project) {
        if (!project || !loadGroupsOnly && app.appBarCentralTabs.currentIndex !== experimentPage.page || app.activeGroup?.collapsed)
            return false;
        for (let step = 0; step < 12 && project.experiments.count > 0 && project.canUndo; ++step) {
            project.undo();
            decided(project);
        }
        if (project.experiments.count !== 0 || project.structures.count !== 1 || project.path !== ground.path || project.title !== ground.title ||
                project.includeDataOnSave !== ground.copy || openMessages().length > 0)
            return false;
        if (project.modified)
            saveNow(project);
        return true;
    }

    // Asked while a change is still being calculated, a save answers false and is written once that is done (ADR-0149).
    function saveNow(project) {
        verify(Session.save() || Session.lastError === "", "The project is saved: " + Session.lastError);
        tryVerify(() => { settle(); return !project.modified && !project.saving; }, 8000, "The save has ended");
    }

    function input() {
        const fixture = SettingsProof.fileObservation(mailbox, "load-files.json");
        verify(fixture.exists, "The file chooser inputs and independent references are available");
        return JSON.parse(fixture.text);
    }

    function prepare(kind, radiation, tof = false) {
        resetProject();
        const project = Session.project;
        if (tof) {
            verify(project.setExperimentType(0, "beamMode", "time-of-flight"),
                   "The GSAS RALF input is measured on a time-of-flight instrument");
            const instrument = project.currentExperiment.instrument;
            instrument.parameterNamed("setup_twotheta_bank").value = 76.25;
            instrument.parameterNamed("calib_d_to_tof_linear").value = 4321.125;
        } else if (kind === "single crystal") {
            verify(project.setExperimentType(0, "sampleForm", kind),
                   "The empty experiment can be configured for reflections");
        } else {
            const wavelength = project.currentExperiment.instrument.parameterNamed("setup_wavelength");
            verify(wavelength !== null, "A constant-wavelength experiment has a wavelength to configure");
            wavelength.value = 1.54;
        }
        if (radiation) {
            verify(project.setExperimentType(0, "radiationProbe", radiation),
                   "The empty experiment uses the instrument source's radiation probe");
            verify(project.setNewExperimentType("radiationProbe", radiation),
                   "Create experiment uses the instrument source's radiation probe");
        }
        project.askDataLoadOptions = true;
        showExperiments();
        return project;
    }

    function openMenu(route, row = 0) {
        let instrument = false;
        if (route === "create-data" || route === "create-instrument") {
            instrument = route === "create-instrument";
            const dialog = createDialog();
            const name = "experiments.createDialog." + (instrument ? "loadResolution" : "loadData");
            const control = findChild(dialog, name);
            verify(control !== null, "The creation dialog offers the requested file entry point");
            click(control);
        } else if (route === "instrument-cell") {
            instrument = true;
            const experiment = Session.project.currentExperiment;
            const name = experiment.instrumentFile ? "experiments.instrument.0" : "experiments.loadInstrument.0";
            const control = findChild(pageItem(), name);
            verify(control && control.visible && control.enabled, "The Experiment row exposes the live instrument control for the selected powder row");
            click(control);
        } else if (route === "datasets-add") {
            const datasets = pageControl("group.datasets");
            if (datasets.collapsed)
                click(datasets.titleArea);
            click(pageControl("datasets.load"));
        } else {
            const name = (route === "table-replace" ? "experiments.datasets." : "experiments.loadData.") + row;
            const cell = pageControl(name);
            if (route === "table-replace") {
                click(cell);
            } else {
                const load = Render.descendants(cell).find(item => item !== cell && item.text === "Load" && typeof item.clicked === "function");
                verify(load && load.enabled, "The empty experiment cell provides its Load button");
                click(load);
            }
        }
        const name = instrument ? "experiments.instrumentMenu" : "experiments.load.dataMenu";
        let menu;
        tryVerify(() => {
            menu = Probe.objectsNamed(app, name).find(popup => popup.opened);
            return menu !== undefined;
        }, 3000, "The real entry point opens the shared file menu");
        renderedLoadMenu = menu;
        return menu;
    }

    function createDialog() {
        let dialog = findChild(app, "experiments.createDialog");
        if (!dialog?.opened) {
            click(pageControl("experiments.create"));
            tryVerify(() => { settle(); return !!(dialog = findChild(app, "experiments.createDialog"))?.opened; }, 5000,
                      "Pointer input opens Create experiment");
        }
        return dialog;
    }

    function createButton(dialog) { return Ui.dialogButton(dialog, "experiments.createDialog.create"); }
    function cancelButton(dialog) { return Ui.dialogButton(dialog, "experiments.createDialog.cancel"); }

    // An offscreen window runs a popup's opening and closing only as the test advances its clock.
    function waitForPopup(popup, property, expected, message, timeout = 2000) {
        tryVerify(() => {
            settle();
            return popup[property] === expected;
        }, timeout, message);
    }

    function draftField(dialog, kind) {
        const field = findChild(dialog, "experiments.createDialog." + kind + "Path");
        verify(field && field.visible && field.readOnly, "The draft path is a visible read-only field");
        compare(field.placeholderText, "No file", "The draft path has the approved empty placeholder");
        return field;
    }

    function sourcePath(name) { return localPath(input().paths[name]); }

    readonly property var fieldItems: ({
        "Wavelength": "setup_wavelength", "Wavelength 1": "setup_wavelength",
        "Wavelength 2": "setup_wavelength_2", "Intensity ratio 2/1": "setup_wavelength_2_to_1_ratio",
        "TOF offset": "calib_d_to_tof_offset", "TOF linear": "calib_d_to_tof_linear",
        "TOF quadratic": "calib_d_to_tof_quadratic"
    })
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

    // The window's two message dialogs exist from its start, so they are looked up once. The small window has none, so
    // there the refusals they would show are kept.
    property var refusals: []
    Connections {
        target: loadGroupsOnly ? Session : null
        function onRefused(message) { refusals = refusals.concat(message); }
    }
    Connections {
        target: loadGroupsOnly ? Session.project : null
        function onRefused(message) { refusals = refusals.concat(message); }
    }
    function openMessages() {
        if (loadGroupsOnly)
            return refusals;
        if (messageDialogs === null)
            messageDialogs = Array.from(Probe.objectsNamed(app, "refusal.dialog")).concat(Array.from(Probe.objectsNamed(app, "change.error")));
        return messageDialogs.filter(dialog => dialog.visible).map(dialog => String(dialog.message ?? dialog.objectName));
    }
    function closeMessages() {
        refusals = [];
        if (openMessages().length === 0)
            return;
        for (const dialog of messageDialogs.filter(item => item.visible))
            dialog.close();
        settle();
    }

    // A change whose calculation is refused is taken back only after that calculation, and until then no edit is taken.
    // Asked on turns of the event loop that follow one another, so an answer still on its way is seen.
    function decided(project) {
        const ready = () => !project.calculating && !project.loadingData && !project.newExperimentWaiting && project.readyForEdit();
        const end = Date.now() + 14000;
        let turns = 0;
        while (turns < 3 && Date.now() < end) {
            settle();
            turns = ready() ? turns + 1 : 0;
            wait(turns > 0 ? 0 : 10);
        }
        compare(turns, 3, "Nothing is left to read, to calculate or to decide");
    }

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

    // tryVerify counts its own waits, so a check that reads the whole window would run far past its limit.
    function waitedFor(condition, limit, what) {
        const end = Date.now() + limit;
        let met = condition();
        while (!met && Date.now() < end) {
            wait(10);
            met = condition();
        }
        verify(met, what);
    }

    // Why the dialog did not take a file, wherever it says so; where that stands is reason_place's.
    function shownReasons(dialog) {
        return openMessages().concat(dialog.visible ? drawnReason(dialog).map(item => item.text) : []).map(String);
    }

    function refusedWithReason(dialog, what) {
        waitedFor(() => { settle(); return !Session.project.loadingData && shownReasons(dialog).some(text => text.trim() !== ""); }, 8000,
                  "The user is told why " + what + " is not taken");
        const reasons = shownReasons(dialog);
        closeMessages();
        verify(dialog.opened, "Create experiment stays open after a refusal of " + what);
        return reasons;
    }

    // A refused file is named in its row with the reason, and Create waits until another is chosen.
    function namesRefused(dialog, kind, file) {
        refusedWithReason(dialog, "the refused file " + file);
        compare(draftField(dialog, kind).fullText, sourcePath(file), "The refused file is named in its row");
        verify(!createButton(dialog).enabled, "Create is off while a refused file is named");
    }

    function dismissCreate(dialog) {
        click(cancelButton(dialog));
        waitForPopup(dialog, "visible", false, "Cancel closes Create experiment", 5000);
    }

    function pressCreateAndWait(project, dialog) {
        tryVerify(() => { settle(); return createButton(dialog).enabled; }, 14000, "Create is on once everything is chosen");
        click(createButton(dialog));
        waitForPopup(dialog, "visible", false, "Create closes the dialog", 14000);
        decided(project);
        compare(openMessages(), [], "Create brings up no message");
    }

    function waitForDraftPath(dialog, kind, file) {
        const field = draftField(dialog, kind);
        tryCompare(field, "fullText", sourcePath(file), 5000, "The read-only field holds the loaded file's whole path");
        verify(field.text.endsWith(file), "ADR-0017: the path is cut in its middle, so the file's name still shows");
        tryVerify(() => { settle(); return !Session.project.calculating && findChild(dialog, "experiments.createDialog.loadData").enabled; }, 7000,
                  "The chosen file settles before the dialog accepts another action");
        verify(dialog.opened, "Loading a file keeps Create experiment open");
        compare(openMessages(), [], "Choosing a file brings up no message");
        compare(field.fullText, sourcePath(file), "The chosen file stays in the dialog until Create");
        if (previousTips === "") {
            previousTips = TooltipSettings.level(Preferences);
            TooltipSettings.setLevel(Preferences, "All");
        }
        mouseMove(field, field.width / 2, field.height / 2);
        tryVerify(() => Render.texts(Ui.windowRoot(app)).some(item => Ui.rendered(item) && item.text === sourcePath(file) && !Render.descendants(field).includes(item)), 5000, "Hovering the field renders the entire path in a separate tooltip");
        mouseMove(app.contentItem, 1, 1);
    }

    function draftChooser(kind) {
        const menu = openMenu(kind === "instrument" ? "create-instrument" : "create-data");
        return visibleChooser(sourceRows(menu, kind, true)[0]);
    }

    function check_draft_defaults() {
        const project = prepare("powder");
        verify(project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})),
               "The no-data witness has a real structure for its simulation");
        const dialog = createDialog();
        verify(waitForPolish(dialog.contentItem), "The Create sections finish layout before their order is checked");
        const headings = ["Type", "Instrument", "Data"].map(label => Render.texts(dialog.contentItem).find(item => item.visible && item.text.startsWith(`<b>${label}</b>`)));
        verify(headings.every(Boolean), "Create shows the three approved section headings");
        const y = headings.map(item => item.mapToItem(dialog.contentItem, 0, 0).y);
        verify(y[0] < y[1] && y[1] < y[2], "Type precedes Instrument, which precedes Data");
        for (const [kind, buttonName, label] of [["instrument", "loadResolution", "Load instrument file"], ["data", "loadData", "Load data"]]) {
            const field = draftField(dialog, kind);
            const button = findChild(dialog, "experiments.createDialog." + buttonName);
            verify(button && button.visible && button.text === label, "Each file row starts with the button that says what it loads: " + label);
            compare(field.text, "", "The empty path uses the placeholder before any file is loaded");
            const left = button.mapToItem(dialog.contentItem, 0, 0);
            const right = field.mapToItem(dialog.contentItem, 0, 0);
            const gap = right.x - left.x - button.width;
            verify(gap >= -1 && Math.abs(field.width - (2 * button.width + gap)) <= 2, "The path spans the two columns to the right of Load");
        }
        const text = headings.map(item => item.text.replace(/<[^>]*>/g, ""));
        // The owner's wording of 29 December 2026.
        compare(text[1], "Instrument · Load an instrument file, or set the wavelength here.", "The instrument section says how to give the wavelength");
        compare(text[2], "Data · Load measured data, or leave empty to simulate the pattern.", "The data section describes simulation without a file");
        const before = project.experiments.count;
        click(createButton(dialog));
        tryVerify(() => { settle(); return !dialog.visible; }, 14000, "Create releases the dialog");
        decided(project);
        compare(project.experiments.count, before + 1, "Create inserts one experiment");
        const experiment = project.currentExperiment;
        compare(experiment.instrument.parameterNamed("setup_wavelength").value, 1, "An experiment created without an instrument file gets the documented one-angstrom default");
        verify(experiment.calculationOnly && !experiment.instrumentFile, "An experiment created without files starts in calculation-only mode with default instrument values");
    }

    function check_draft_files_data() {
        return [
            {
                tag: "cwl-create",
                instrument: "beam.prm",
                file: "values.xye",
                keep: true,
                parameter: "setup_wavelength",
                field: "Wavelength",
                value: 1.01,
                rows: "text"
            },
            {
                tag: "tof-cancel",
                instrument: "tof.instprm",
                file: "uncalibrated.gsa",
                keep: false,
                parameter: "calib_d_to_tof_linear",
                field: "TOF linear",
                value: 16000,
                rows: "gsas"
            },
            {
                tag: "cwl-cancel-clean",
                instrument: "beam.prm",
                file: "values.xye",
                keep: false,
                clean: true,
                parameter: "setup_wavelength",
                field: "Wavelength",
                value: 1.01,
                rows: "text"
            }
        ];
    }

    function draftOptions(dialog, file, accepted, uncheck = []) {
        choose(draftChooser("data"), file, null, accept => accept());
        const options = findChild(app, "dataLoad.options");
        tryVerify(() => { settle(); return options.opened; }, 7000, "The selected pattern reaches the real data load question");
        verify(dialog.opened, "Create experiment stays open while data options are answered");
        compare(options.essentials.map(entry => entry.item), [], "The data question asks for no value that Create experiment shows itself");
        if (accepted) {
            MeasuredLoad.confirm(this, app, {uncheck});
            waitForDraftPath(dialog, "data", file);
        } else
            click(options.standardButton(Dialog.Cancel));
        tryVerify(() => { settle(); return !options.visible; }, 3000, "The answered question returns to Create experiment");
    }

    // Every dialog opened anew starts empty: what an earlier one collected is forgotten.
    function startsEmpty(what) {
        const dialog = createDialog();
        for (const kind of ["instrument", "data"])
            compare(draftField(dialog, kind).text, "", what + " forgets the chosen file: " + kind);
        return dialog;
    }

    function check_draft_files(data) {
        const project = prepare("powder");
        if (data.rows === "gsas")
            verify(project.setNewExperimentType("beamMode", "time-of-flight"), "The new experiment is configured for TOF data");
        const original = project.currentExperiment;
        const savedTitle = project.title;
        if (data.clean) {
            // Asked while a change is still being calculated, a save answers false and is written once that is done (ADR-0149).
            verify(Session.save() || Session.lastError === "", "A named save establishes the clean revision before the dialog: " + Session.lastError);
            tryVerify(() => {
                settle();
                return !project.modified;
            }, 5000, "The starting revision is saved before creating its Redo");
        }
        project.title = "Before the draft";
        if (!data.keep) {
            if (!data.clean)
                project.title = "Older Redo";
            project.undo();
            tryVerify(() => project.canRedo && project.modified === !data.clean, 5000, "Undo establishes an older Redo and the intended starting modified mark");
        }
        const before = project.experiments.count;
        const steps = () => [project.canUndo, project.undoLabel, project.canRedo, project.redoLabel, project.modified, project.title];
        const history = steps();
        const untouched = when => {
            decided(project);
            compare(project.experiments.count, before, when + " puts no experiment into the project");
            compare(project.currentExperiment, original, when + " leaves the shown experiment");
            compare(steps(), history, when + " leaves Undo, Redo and the modified mark");
        };
        const dialog = createDialog();
        draftOptions(dialog, data.file, false);
        compare(draftField(dialog, "data").text, "", "Cancelling the question leaves the data path empty");

        choose(draftChooser("instrument"), data.instrument, null, accept => accept());
        waitForDraftPath(dialog, "instrument", data.instrument);
        fuzzyCompare(Number(valueField(dialog, data.field).text), data.value, 1e-9, "The dialog shows the independently specified instrument coefficient");
        untouched("The chosen instrument file");

        choose(draftChooser("data"), "corrupt.xye", null, accept => accept());
        namesRefused(dialog, "data", "corrupt.xye");
        compare(draftField(dialog, "instrument").fullText, sourcePath(data.instrument), "Refused data keeps the chosen instrument in its own field");
        untouched("The refused pattern");

        draftOptions(dialog, data.file, true);
        untouched("The chosen pattern");
        if (!data.keep) {
            dismissCreate(dialog);
            untouched("Cancel");
            verify(project.canRedo, "Cancel keeps the Redo that existed before the dialog");
            project.redo();
            tryCompare(project, "title", data.clean ? "Before the draft" : "Older Redo", 5000, "Redo after Cancel replays the original title edit");
            project.undo();
            tryCompare(project, "title", data.clean ? savedTitle : "Before the draft", 5000, "Undo still returns to the revision before the dialog");
            compare(project.experiments.count, before, "The history contains no experiment of the dialog");
            dismissCreate(startsEmpty("Cancel"));
            return;
        }

        pressCreateAndWait(project, dialog);
        compare(project.experiments.count, before + 1, "Create publishes just one experiment for the two files");
        verify(project.currentExperiment !== original, "Create selects the published experiment");
        fuzzyCompare(project.currentExperiment.instrument.parameterNamed(data.parameter).value, data.value, 1e-9, "The published experiment holds the imported instrument value");
        measured(project, input().rows[data.rows]);
        project.undo();
        decided(project);
        compare(project.experiments.count, before, "One Undo removes the experiment and both of its files");
        verify(project.currentExperiment.calculationOnly && !project.currentExperiment.instrumentFile, "Undo leaves the original experiment without either file");
        project.redo();
        decided(project);
        compare(project.experiments.count, before + 1, "One Redo restores the experiment with both files");
        // Redo leaves the selection where Undo put it, as it does after a Create without files.
        project.currentExperimentIndex = before;
        fuzzyCompare(project.currentExperiment.instrument.parameterNamed(data.parameter).value, data.value, 1e-9, "Redo restores the authored instrument value");
        measured(project, input().rows[data.rows]);
    }

    function check_draft_instrument_refusal() {
        const project = prepare("powder");
        const before = project.experiments.count;
        const dialog = createDialog();
        typeValue(dialog, "Wavelength", "1.54");
        draftOptions(dialog, "values.xye", true);
        choose(draftChooser("instrument"), "beam.foreign", null, accept => accept());
        namesRefused(dialog, "instrument", "beam.foreign");
        compare(draftField(dialog, "data").fullText, sourcePath("values.xye"), "Refusing an instrument preserves the chosen data path");
        compare(valueField(dialog, "Wavelength").text, "1.54", "Refusing an instrument preserves the typed wavelength");
        choose(draftChooser("instrument"), "beam.prm", null, accept => accept());
        waitForDraftPath(dialog, "instrument", "beam.prm");
        pressCreateAndWait(project, dialog);
        compare(project.experiments.count, before + 1, "With another instrument file the choices make one experiment");
        fuzzyCompare(project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.01, 1e-9, "The wavelength of the file chosen last reaches the experiment");
        measured(project, input().rows.text);
    }

    function check_draft_calculation_refusal_data() {
        return ["instrument", "data"].map(tag => ({tag}));
    }

    function check_draft_calculation_refusal(data) {
        const project = prepare("powder");
        verify(project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})),
               "The new powder experiment links a real structure for its calculation");
        const before = project.experiments.count;
        const undo = [project.canUndo, project.undoLabel];
        const dialog = createDialog();
        const instrument = () => {
            choose(draftChooser("instrument"), "offset.prm", null, accept => accept());
            waitForDraftPath(dialog, "instrument", "offset.prm");
        };
        const pattern = () => draftOptions(dialog, "low-angle.xye", true, ["excludedRegions", "background", "scale"]);
        for (const step of data.tag === "instrument" ? [instrument, pattern] : [pattern, instrument])
            step();
        compare(project.experiments.count, before, "Two files that do not fit together are only collected");

        // GSAS ICONS gives the zero offset in centidegrees. Subtracting 5° moves every
        // 1.5–4.125° data point below zero, while the 10–150° simulation still calculates.
        click(createButton(dialog));
        waitedFor(() => { settle(); return shownReasons(dialog).some(text => text.includes("no point remains to calculate")); }, 14000,
                  "Create says that the calculation has no point left inside the physical angular range");
        refusedWithReason(dialog, "the shifted pattern");
        decided(project);
        compare(project.experiments.count, before, "A calculation refusal leaves the project without the experiment");
        compare([project.canUndo, project.undoLabel], undo, "A calculation refusal leaves no step");
        compare(draftField(dialog, "instrument").fullText, sourcePath("offset.prm"), "The instrument file stays chosen after the refusal");
        compare(draftField(dialog, "data").fullText, sourcePath("low-angle.xye"), "The data file stays chosen after the refusal");

        // Another pattern replaces the refused one, and the same dialog creates the experiment.
        draftOptions(dialog, "values.xye", true);
        pressCreateAndWait(project, dialog);
        compare(project.experiments.count, before + 1, "The corrected choice makes one experiment");
        const parameters = project.currentExperiment.instrument;
        fuzzyCompare(parameters.parameterNamed("setup_wavelength").value, 1.01, 1e-9, "The instrument file's wavelength survives the refusal");
        fuzzyCompare(parameters.parameterNamed("calib_twotheta_offset").value, 5, 1e-9, "The instrument file's calibration survives the refusal");
        measured(project, input().rows.text);
    }

    function check_draft_interrupted() {
        const project = prepare("powder");
        const original = project.currentExperiment;
        const count = project.experiments.count;
        const dialog = createDialog();
        draftChooser("instrument");
        verify(!createButton(dialog).enabled, "Create waits for the open file chooser");
        dialog.close();
        waitForPopup(dialog, "visible", false, "Create experiment closes over its file chooser", 5000);
        tryVerify(() => SettingsProof.projectFileDialogs(app, false).length === 0, 5000, "Closing Create experiment closes its file chooser");
        compare(project.experiments.count, count, "Dismissing the chooser leaves no experiment behind");

        const reopened = createDialog();
        choose(draftChooser("data"), "values.xye", null, accept => accept());
        const options = findChild(app, "dataLoad.options");
        tryVerify(() => {
            settle();
            return options?.opened;
        }, 5000, "The second dialog reaches an outstanding file question");
        verify(!createButton(reopened).enabled, "Create waits for the outstanding load");
        reopened.close();
        tryVerify(() => { settle(); return !options.visible && !project.loadingData; }, 5000,
                  "Closing Create experiment ends the outstanding load and closes its question");
        decided(project);
        compare(project.experiments.count, count, "Neither interrupted load publishes an experiment");
        compare(project.currentExperiment, original, "The original experiment remains selected");
        dismissCreate(startsEmpty("An interrupted load"));
    }

    function check_draft_pointer_menus_data() {
        return [
            {tag: "light-ordinary", width: 1280, dark: false},
            {tag: "dark-ordinary", width: 1280, dark: true},
            {tag: "light-narrow", width: 360, dark: false},
            {tag: "dark-narrow", width: 360, dark: true}
        ];
    }

    function check_draft_pointer_menus(data) {
        const theme = Style.Colors.theme;
        const size = [app.width, app.height];
        try {
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            app.width = 1280;
            app.height = 760;
            prepare("powder");
            app.width = data.width;
            app.height = data.width === 360 ? 600 : 760;
            tryCompare(app, "width", data.width, 5000, "The pointer check uses the requested window width");
            Ui.waitForWorkflowPage(this, app, () => settle());
            const narrow = data.width === 360;
            const sidebar = findChild(Ui.page(app), "workflow.experiment.sidebarHost");
            if (narrow && !Ui.exposed(sidebar))
                Ui.click(this, Probe, app, "appBar.button.sideBar");
            tryVerify(() => {
                settle();
                const page = Ui.page(app)?.item;
                const sidebar = page && Ui.find(page, "workflow.experiment.sidebarHost");
                const main = page && Ui.find(page, "workflow.experiment.mainContent");
                return sidebar && Ui.exposed(sidebar) &&
                    (narrow ? Math.abs(sidebar.width - data.width) <= 1 && !Ui.exposed(main) : Ui.exposed(main));
            }, 5000, "The actual Experiment sidebar is usable in the selected single-pane or two-pane layout");
            const create = pageControl("experiments.create");
            tryVerify(() => {
                settle();
                Ui.scrollIntoView(create);
                return Ui.exposed(create);
            }, 5000, "The resized Experiment sidebar exposes the real Create button");
            checkDraftTypeMenus();
            // The dialog remembers the last chosen type, and a single crystal takes no instrument file.
            prepare("powder");
            for (const [kind, destinations] of [
                ["instrument", ["file"]],
                ["data", ["file", "folder", "onlineLoad", "webAddress"]]
            ]) {
                for (const [index, destination] of destinations.entries()) {
                    const dialog = createDialog();
                    const menu = openMenu("create-" + kind);
                    const entry = sourceRows(menu, kind, true)[index];
                    verify(waitForPolish(entry), "The actual menu entry completes layout before pointer input");
                    const point = Ui.clickPoint(entry);
                    verify(point, "The menu entry has an exposed pointer target");
                    const screen = entry.mapToItem(app.contentItem, point.x, point.y);
                    verify(screen.x >= 0 && screen.x < app.width && screen.y >= 0 && screen.y < app.height,
                           "The menu entry is on screen at the selected width");
                    // Send the click to the window at the entry's position so the modal stack arbitrates it.
                    mouseClick(app.contentItem, screen.x, screen.y);
                    if (destination === "file" || destination === "folder") {
                        const folder = destination === "folder";
                        let chooser;
                        tryVerify(() => {
                            chooser = SettingsProof.projectFileDialogs(app, folder)[0];
                            return !!chooser;
                        }, 3000, "Clicking the visible menu item opens the matching native picker: " + kind + " " + destination);
                        chooser.reject();
                    } else {
                        let popup;
                        tryVerify(() => {
                            settle();
                            popup = Probe.objectsNamed(app, destination).find(item => item.opened);
                            return !!popup;
                        }, 3000, "Clicking the visible menu item opens the matching popup: " + destination);
                        popup.close();
                        waitForPopup(popup, "visible", false, "The chosen source closes before the next pointer trial", 3000);
                    }
                    verify(dialog.opened, "Clicking a source leaves Create experiment open underneath");
                    dialog.reject();
                    waitForPopup(dialog, "visible", false, "Each source is tried from a fresh Create dialog", 3000);
                }
            }
        } finally {
            Style.Colors.theme = theme;
            app.width = size[0];
            app.height = size[1];
        }
    }

    function draftPointer(item) {
        const point = Ui.pointerAfterFrame(this, app, item);
        const screen = item.mapToItem(app.contentItem, point.x, point.y);
        verify(screen.x >= 0 && screen.x < app.width && screen.y >= 0 && screen.y < app.height,
               "The selector or popup item is inside the window");
        return screen;
    }

    function checkDraftTypeMenus() {
        for (const [axis, choice] of [
            ["sampleForm", "single crystal"],
            ["beamMode", "time-of-flight"]
        ]) {
            const dialog = createDialog();
            const field = Ui.experimentTypeField(this, dialog, axis);
            const index = field.options.indexOf(choice);
            verify(field.enabled && field.token !== choice && index >= 0,
                   "The selected draft has an enabled, different alternative for " + axis);
            Ui.scrollIntoView(field);
            let point = draftPointer(field);
            mouseClick(app.contentItem, point.x, point.y);
            waitForPopup(field.popup, "opened", true, "Left click opens the Create selector's option list");
            const list = field.popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            let option;
            tryVerify(() => (option = list.itemAtIndex(index)) && option.enabled && Ui.clickPoint(option),
                      2000, "The alternative is exposed at its position in the actual list");
            point = draftPointer(option);
            mouseClick(app.contentItem, point.x, point.y);
            tryCompare(field, "token", choice, 2000, "A pointer click at the list option selects the authored alternative");
            waitForPopup(field.popup, "visible", false, "The list closes after the pointer selection");

            point = draftPointer(field);
            mouseClick(app.contentItem, point.x, point.y, Qt.RightButton);
            const name = field.category + "." + field.name;
            let link;
            tryVerify(() => {
                settle();
                link = Render.descendants(Ui.windowRoot(app)).find(item => item.text === name && Ui.rendered(item) &&
                    typeof item.clicked === "function" && Ui.clickPoint(item));
                return !!link;
            }, 2000, "Right click exposes the selected field's CIF context menu");
            point = draftPointer(link);
            // Press the documentation button through the window's popup stack and cancel the click by leaving it.
            mousePress(app.contentItem, point.x, point.y);
            try {
                tryCompare(link, "pressed", true, 2000, "The context menu receives pointer input above Create experiment");
            } finally {
                mouseMove(app.contentItem, 1, 1);
                mouseRelease(app.contentItem, 1, 1);
            }
            const menu = Probe.objectsWithProperty(app, "contentModel").find(item => item.opened && typeof item.dismiss === "function");
            verify(menu, "The open context menu can be closed");
            menu.dismiss();
            waitForPopup(menu, "visible", false, "The context menu closes before the next trial");
            verify(dialog.opened, "Both selector popups leave the Create dialog open");
            dialog.reject();
            waitForPopup(dialog, "visible", false, "Create closes before the next selector", 3000);
        }
    }

    function itemList(menu) {
        return Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .filter(item => item && item.visible && typeof item.triggered === "function");
    }

    // Before: format actions with extension hints. After: source actions with no hints.
    function sourceRows(menu, kind, draft = false) {
        const rows = itemList(menu).filter(item => !draft || item.enabled);
        const expected = kind === "instrument" ? (draft ? ["From a file on this computer…"] : ["From a file on this computer…", "Save instrument file as…"]) : ["From files on this computer…", "From a folder on this computer…", "From EasyDiffraction database…", "From web address…"];
        compare(rows.map(row => row.text), expected, "The menu lists exactly the approved source actions");
        verify(rows.every(row => (row.hint ?? "") === ""), "The source actions carry no secondary hints");
        verify(rows[0].enabled, "The local-file action opens the chooser");
        return rows;
    }

    function familyFilter(row) {
        return row[1] + " (" + row[2].split(" ").map(suffix => "*" + suffix).join(" ") + ")";
    }

    function visibleChooser(action) {
        click(action);
        let dialogs = [];
        tryVerify(() => {
            dialogs = Array.from(SettingsProof.projectFileDialogs(app, false));
            return dialogs.length === 1;
        }, 3000, "The local-file source opens one real desktop file dialog");
        return dialogs[0];
    }

    // Before: reopen through a family menu action or its All files alternate.
    // After: select a family in the same chooser or leave its aggregate filter selected.
    function choose(chooser, filename, family, finish) {
        const index = family ? Array.from(chooser.nameFilters).indexOf(familyFilter(family)) : 0;
        verify(index >= 0, "The shared chooser contains the requested family filter");
        chooser.selectedNameFilter.index = index;
        compare(chooser.selectedNameFilter.index, index, "The requested chooser filter is active");
        finish(() => verify(SettingsProof.chooseProjectLocation(chooser, input().paths[filename], false),
                            "The real chooser delivers the selected file URL"));
    }

    function measured(project, expected) {
        const observed = Probe.rows(project.currentExperiment.pattern)
            .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
        compare(observed.length, expected.length, "The loaded pattern contains every reference observation");
        for (let row = 0; row < expected.length; ++row)
            for (let column = 0; column < expected[row].length; ++column)
                fuzzyCompare(observed[row][column], expected[row][column], 1e-8,
                             "The loaded observation matches the independent axis, count or uncertainty");
    }

    function check_families_data() {
        return ["table-load", "table-replace", "datasets-add", "instrument-cell",
                "create-data", "create-instrument", "reflections"].map(tag => ({tag}));
    }

    function check_prepare_datasets() {
        app.height = 1500;
        const project = prepare("powder");
        MeasuredLoad.run(this, app, project, () => project.loadDataInto(project.currentExperiment,
                         input().paths["values.xye"]));
        project.setDataJoin(project.currentExperiment);
        MeasuredLoad.run(this, app, project, () => project.loadDatasets(project.currentExperiment,
                         [input().paths["second.xye"]], false, true));
        tryCompare(project.datasets, "count", 2, 5000,
                   "The grouped experiment has two datasets and exposes its Add route");
    }

    function check_families(data) {
        const kind = data.tag.includes("instrument") ? "instrument" : data.tag === "reflections" ? "single crystal" : "powder";
        if (data.tag !== "datasets-add") {
            const project = prepare(kind);
            if (data.tag === "table-replace")
                MeasuredLoad.run(this, app, project, () => project.loadDataInto(project.currentExperiment, input().paths["values.xye"]));
        }
        const draft = data.tag.startsWith("create-");
        if (draft) {
            const table = openMenu(kind === "instrument" ? "instrument-cell" : "table-load");
            const tableSources = sourceRows(table, kind).filter(item => item.text.startsWith("From ")).map(item => item.text);
            table.close();
            tryCompare(table, "opened", false, 3000, "The table menu closes before the Create menu opens");
            const dialog = createDialog();
            const menu = openMenu(data.tag);
            verify(dialog.opened, "Opening the file menu keeps the same Create dialog open");
            compare(sourceRows(menu, kind, true).map(item => item.text), tableSources,
                    "Create offers the same load sources as the corresponding table cell");
        } else {
            sourceRows(openMenu(data.tag), kind);
        }
        verify(SettingsProof.key(renderedLoadMenu.contentItem, Qt.Key_Escape), "Escape is sent to the window that owns the open menu");
        tryCompare(renderedLoadMenu, "opened", false, 3000, "Escape dismisses the shared file menu");
    }

    // Qt's own chooser, which stands in where the platform has none, answers with one file whatever is selected
    // (QQuickPlatformFileDialog::selectedFiles), so both files go where the chooser's answer sends several. Closing it
    // counts as Cancel, which takes back an agreed replacement, so a caller that replaces data closes it after the load.
    function chooseMany(chooser, selection) {
        compare(chooser.fileMode, FileDialog.OpenFiles, "The chooser takes several files at once");
        const group = Probe.objectsWithProperty(app, "countedFile").find(item => typeof item.askDatasets === "function");
        verify(group, "The experiments group receives the chosen files");
        const {experiment, intent} = chooser;
        verify(experiment, "The chooser belongs to the experiment it was opened for");
        chooser.intent = null;
        group.askDatasets(experiment, selection.files.map(file => Qt.resolvedUrl(file)), [], null, intent?.joining ?? false);
    }

    function check_add_intent_data() {
        return ["file-one", "file-many", "folder-one", "folder-many"].map(tag => ({tag}));
    }

    function check_add_intent(data) {
        check_prepare_datasets();
        const project = Session.project;
        const folder = data.tag.startsWith("folder");
        const count = data.tag.endsWith("many") ? 2 : 1;
        const selection = input().selections[count];
        verify(project.createExperiment(), "An unrelated empty experiment supplies the competing menu");
        const other = project.currentExperiment;
        const otherGroup = project.currentExperimentGroup;
        project.currentExperimentGroup = 0;
        const target = project.currentExperiment;
        verify(target !== other, "The original Add and competing Replace belong to different experiments");
        const originalGroups = project.experimentGroups.count;
        const originalFiles = Probe.rows(project.datasets).map(row => row.file);
        const rows = sourceRows(openMenu("datasets-add"), "powder");
        click(rows[folder ? 1 : 0]);
        let chooser;
        tryVerify(() => {
            chooser = SettingsProof.projectFileDialogs(app, folder)[0];
            return chooser !== undefined;
        }, 4000, "Add opens the native source picker");
        // Previously a dismissed replacement menu cleared Add on the pending request.
        // The original answer must publish additional datasets on its own experiment.
        MeasuredLoad.run(this, app, project, () => {
            SettingsProof.withBackgroundWorkHeld(() => {
                if (!folder && count > 1) {
                    chooseMany(chooser, selection);
                    chooser.close();
                } else
                    verify(SettingsProof.chooseProjectLocation(chooser, folder ? selection.folder : selection.files[0], folder),
                           "The native picker submits the authored files or folder");
                tryCompare(chooser, "visible", false, 3000, "The original native chooser has handed off its selection");
                closeCompetingLoadMenu(other);
            });
            if (count > 1) {
                let question;
                tryVerify(() => {
                    settle();
                    question = Probe.objectsNamed(app, "datasets.choice").find(popup => popup.opened);
                    return question !== undefined;
                }, 6000, "The completed selection opens the shared datasets question");
                const add = findChild(question.contentItem, "datasets.separate");
                compare(add.text, "One dataset of this experiment per file",
                        "The pending Add keeps its dataset organization after a replacement menu was dismissed");
                click(question.standardButton(Dialog.Ok));
            }
        });
        compare(project.experimentGroups.count, originalGroups, "Add keeps the original experiment group count");
        project.currentExperimentGroup = otherGroup;
        verify(project.currentExperiment.calculationOnly, "The unrelated experiment received no data");
        project.currentExperimentGroup = 0;
        const names = Probe.rows(project.datasets).map(row => row.file);
        compare(names.length, originalFiles.length + count, "The requested files add their own dataset rows");
        verify(originalFiles.every(file => names.includes(file)), "Add retains every previously loaded dataset");
        verify(selection.files.every(file => names.includes(file.split("/").pop())), "The initiating experiment holds every new dataset");
    }

    function check_separate_files_data() {
        return ["ordinary", "replace-scan"].map(tag => ({tag}));
    }

    function check_separate_files(data) {
        const project = prepare("powder");
        const selection = input().selections[2];
        if (data.tag === "replace-scan") {
            MeasuredLoad.run(this, app, project, () => {
                verify(project.loadDatasets(project.currentExperiment,
                       input().selections.scan, true, false),
                       "Two original patterns establish a real scan");
            });
            verify(project.scan, "The replacement witness really starts from a scan");
        }
        const menu = openMenu(data.tag === "replace-scan" ? "table-replace" : "table-load");
        click(sourceRows(menu, "powder")[0]);
        if (data.tag === "replace-scan") {
            let confirmation;
            tryVerify(() => {
                confirmation = Probe.objectsNamed(app, "datasets.replaceScan").find(popup => popup.opened);
                return confirmation !== undefined;
            }, 4000, "Replacing a scan asks for consent");
            click(confirmation.standardButton(Dialog.Ok));
        }
        let chooser;
        tryVerify(() => {
            chooser = SettingsProof.projectFileDialogs(app, false)[0];
            return chooser !== undefined;
        }, 4000, "The local files source opens its chooser");
        chooseMany(chooser, selection);
        let question;
        tryVerify(() => {
            settle();
            question = Probe.objectsNamed(app, "datasets.choice").find(popup => popup.opened);
            return question !== undefined;
        }, 6000, "The picker sends its files to the shared organization dialog");
        const separate = findChild(question.contentItem, "datasets.separate");
        compare(separate.text, "One experiment per file", "The picker offers separate experiments");
        click(separate);
        MeasuredLoad.run(this, app, project, () => {
            click(question.standardButton(Dialog.Ok));
            chooser.close();
        });
        // A separate batch, including a replacement for a scan, formerly switched to Joint.
        verify(!project.scan, "The loaded batch is an ordinary group of separate experiments");
        compare(project.analysis.fittingMode, "single", "Loading separate files starts Analysis in Single");
        const modes = Probe.rows(project.analysis.fittingModeOptions);
        verify(modes.some(mode => mode.enabled && mode.token === "single"),
               "Single is a valid mode for the separate experiments");
    }

    function check_filters_data() {
        return ["powder", "single crystal", "instrument"].map(tag => ({tag}));
    }

    function check_filters(data) {
        prepare(data.tag);
        const route = data.tag === "instrument" ? "instrument-cell" : "table-load";
        // Before: each family opened its own filtered picker, with a union in the series picker.
        // After: the one picker starts on the union and lists every supported family beneath it.
        const chooser = visibleChooser(sourceRows(openMenu(route), data.tag)[0]);
        // The native reader matrix also exercises NeXus unconditionally in this build.
        const families = input().families[data.tag];
        const filters = Array.from(chooser.nameFilters);
        const aggregate = /^All supported files \((.*)\)$/.exec(filters[0]);
        verify(aggregate !== null, "The first file type is All supported files");
        const globs = new Set();
        for (const row of families)
            for (const suffix of row[2].split(" "))
                globs.add("*" + suffix);
        compare([...new Set(aggregate[1].split(" "))].sort(), [...globs].sort(),
                "The first filter includes every supported suffix in this picker");
        compare(filters.slice(1).filter(filter => filter !== "All files (*)"), families.map(familyFilter),
                "The type list keeps the approved family names and extensions, including one GSAS entry");
        compare(chooser.selectedNameFilter.index, 0, "The chooser opens on All supported files");
        chooser.selectedNameFilter.index = 1;
        chooser.reject();
        const reopened = visibleChooser(sourceRows(openMenu(route), data.tag)[0]);
        compare(reopened.selectedNameFilter.index, 0, "Reopening restores the All supported files filter");
        reopened.reject();
    }

    function check_dispatch_data() {
        return [
            {tag: "text", family: "text", file: "values.xye", rows: "text"},
            {tag: "gsas", family: "gsas", file: "values.gsa", rows: "gsas"},
            {tag: "raw", family: "raw", file: "bank.raw", rows: "gsas"},
            {tag: "nexus", family: "nexus", file: "values.hdf", rows: "nexus"},
            {tag: "gsas-under-text", family: "text", file: "bank.txt", rows: "gsas"},
            {tag: "nexus-under-text", family: "text", file: "renamed.dat", refusal: true},
            {tag: "instprm", family: "gsas", file: "beam.instprm", instrument: true},
            {tag: "irf", family: "fullprof-irf", file: "beam.irf", instrument: true, radiation: "xray"},
            {tag: "prm", family: "gsas", file: "beam.prm", instrument: true},
            {tag: "maud", family: "maud", file: "beam.par", instrument: true, radiation: "xray"},
            {tag: "cif", family: "cif", file: "beam.cif", instrument: true, radiation: "xray"},
            {tag: "edi", family: "edi", file: "beam.edi", instrument: true, radiation: "xray"},
            {tag: "maud-under-cif", family: "cif", file: "maud.cif", instrument: true, radiation: "xray"},
            {tag: "reflections", family: "reflections", file: "values.hkl", reflections: true},
            {tag: "foreign-instrument-suffix", family: "gsas", file: "beam.foreign",
             instrument: true, refusal: true}
        ];
    }

    function check_dispatch(data) {
        for (const allFiles of [false, true]) {
            const kind = data.instrument ? "instrument" : data.reflections ? "single crystal" : "powder";
            const project = prepare(kind, data.radiation, data.rows === "gsas");
            if (data.reflections) {
                const wavelength = project.currentExperiment.instrument.parameterNamed("setup_wavelength");
                verify(wavelength !== null, "The reflection experiment accepts its known wavelength");
                wavelength.value = 0.793;
            }
            const menu = openMenu(data.instrument ? "instrument-cell" : "table-load");
            const chooser = visibleChooser(sourceRows(menu, kind)[0]);
            const family = allFiles ? null : input().families[kind].find(row => row[0] === data.family);
            if (data.refusal) {
                checkRefusal(chooser, data, family, project);
            } else if (data.instrument) {
                choose(chooser, data.file, family, accept => accept());
                tryCompare(project.currentExperiment, "instrumentFile", data.file, 5000, "The selected instrument file is applied to the experiment");
                for (const [name, value] of Object.entries(input().instrument[data.tag])) {
                    const parameter = project.currentExperiment.instrument.parameterNamed(name);
                    verify(parameter !== null, "The project exposes the imported instrument parameter " + name);
                    fuzzyCompare(parameter.value, value, 1e-9, "The instrument value agrees with the independent reference");
                }
            } else {
                choose(chooser, data.file, family, accept => MeasuredLoad.run(this, app, project, accept));
                verify(!project.currentExperiment.calculationOnly, "The experiment has loaded the observations through its chooser");
                if (data.reflections) {
                    const rows = Probe.rows(project.currentExperiment.singleCrystalReflections).map(row => [row.h, row.k, row.l, row.intensityMeas, row.intensityMeasSu]);
                    compare(rows, input().reflections, "The reflection indices and intensities match the input bytes");
                } else {
                    measured(project, input().rows[data.rows]);
                }
            }
        }
    }

    function backgroundPoints(experiment) {
        return Probe.rows(experiment.background).map(row =>
            [String(row.id), row.position, row.intensity.value, row.intensity.free]);
    }

    function check_picker_calculation_takes_back_load() {
        const project = prepare("powder", "neutron");
        verify(project.loadStructure(fixture({file: "easydiffraction/structures/lbco.cif"})),
               "The ordinary experiment has a real structure to calculate");
        const experiment = project.currentExperiment;
        experiment.name = "picker_target";
        experiment.instrument.parameterNamed("calib_twotheta_offset").value = 5;
        decided(project);
        verify(experiment.calculationOnly, "The original simulation can calculate before any measurement is chosen");
        compare(experiment.instrument.parameterNamed("calib_twotheta_offset").value, 5,
                "The offset makes every point of the chosen low-angle file fall below zero");
        for (const [id, position, intensity] of [["old-left", 10, 47], ["old-right", 90, 83]]) {
            const change = experiment.background.changeDefined("add", id, position, intensity, false);
            verify(change.applied, "The simulation accepts the old background point " + id + ": " + change.message);
            decided(project);
        }
        const originalBackground = backgroundPoints(experiment);
        verify(originalBackground.some(row => row[0] === "old-left" && row[2] === 47) &&
               originalBackground.some(row => row[0] === "old-right" && row[2] === 83),
               "The rollback begins with both distinct manual background points");
        const before = [project.canUndo, project.undoLabel, experiment.name, experiment.dataFile];
        const expected = "The data were not loaded, as the pattern cannot be calculated with them: experiment 'picker_target': " +
                         "no point remains to calculate after the excluded regions and the points the 2theta offset moves outside 0 to 180 degrees";
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.dataLoadSettled.connect(record);
        try {
            const chooser = visibleChooser(sourceRows(openMenu("table-load"), "powder")[0]);
            choose(chooser, "low-angle.xye", null, accept => accept());
            MeasuredLoad.confirm(this, app);
            const receipt = project.startedDataLoad();
            verify(receipt > 0, "The picked file reaches the numbered load");
            tryVerify(() => { settle(); return openMessages().includes(expected); }, 14000,
                      "The actual refusal dialog explains that the file's first calculation took back the load");
            tryVerify(() => settlements.length > 0, 5000, "The picked file reaches a terminal decision");
            compare(settlements, [[receipt, false]], "The picked file is refused by its own calculation");
            const restored = project.currentExperiment;
            verify(restored.calculationOnly, "The restored experiment is still a simulation");
            compare(backgroundPoints(restored), originalBackground,
                    "The reversed load restores every old background point, value and Free flag");
            compare(openMessages(), [expected], "The visible notice reports only the calculated load rollback");
            compare([project.canUndo, project.undoLabel, restored.name, restored.dataFile], before,
                    "The reversed load leaves the prior experiment and Undo in place");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
    }

    function requestBackgroundReplacement(project, experiment, file) {
        const answer = () => Probe.objectsNamed(app, "datasets.replaceData").find(item => item.opened);
        project.loadDataInto(experiment, input().paths[file]);
        tryVerify(() => { settle(); return answer() !== undefined; }, 5000,
                  "Replacing the named dataset's observations asks first");
        MeasuredLoad.answerOneWay(this, answer(), true);
        tryVerify(() => project.dataLoadQuestion.active, 5000, "The new file reaches its numbered load question");
        const receipt = project.startedDataLoad();
        verify(receipt > 0, "The replacement owns its own load receipt");
        return receipt;
    }

    function check_rapid_background_notices() {
        const project = prepare("powder", "neutron");
        const targets = ["first_target", "second_target"];
        for (let index = 0; index < targets.length; ++index) {
            if (index > 0)
                verify(project.createExperiment(), "The other replacement has a separate experiment");
            project.currentExperimentIndex = index;
            const experiment = project.currentExperiment;
            experiment.name = targets[index];
            experiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
            experiment.backgroundEstimateMode = "manual";
            experiment.backgroundEstimateUseModel = "ignore";
            MeasuredLoad.run(this, app, project, () => project.loadDataInto(experiment, input().paths["values.xye"]));
        }
        const backgroundMessages = () => Probe.rows(Session.loadWarnings).map(row => row.message).filter(text =>
            text.startsWith("Loading new data replaced the background") || /^Background of .* estimated automatically/.test(text));
        const start = backgroundMessages().length;
        const get = index => {
            project.currentExperimentIndex = index;
            return project.currentExperiment;
        };
        const before = [0, 1].map(index => Probe.rows(get(index).background).map(row => row.intensity.value));
        verify(before.every(values => values.length > 0), "Both experiments have independently replaceable backgrounds");
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        const firstFile = "first-replacement.xye";
        let first = 0;
        let second = 0;
        let overlap = false;
        const startSecond = () => {
            if (!project.calculating || first === 0 || second !== 0 ||
                project.currentExperiment.dataFile !== firstFile ||
                settlements.some(([id]) => id === first))
                return;
            second = -1;
            const answerReplacement = (question, name) => {
                if (name === "datasets.replaceData") {
                    project.answerOneWay(question, true);
                    second = project.startedDataLoad();
                    overlap = project.calculating && !settlements.some(([id]) => id === first);
                }
            };
            project.oneWayAsked.connect(answerReplacement);
            try {
                project.loadDataInto(get(1), input().paths["second-replacement.xye"]);
            } finally {
                project.oneWayAsked.disconnect(answerReplacement);
            }
        };
        project.dataLoadSettled.connect(record);
        project.calculatingChanged.connect(startSecond);
        try {
            first = requestBackgroundReplacement(project, get(0), firstFile);
            MeasuredLoad.confirm(this, app);
            tryVerify(() => second > first, 8000, "The second numbered load starts from the first calculation");
            verify(overlap, "The first replacement is calculating and has no terminal receipt when the second load begins");
            // The one-way answer was already delivered in the calculating notification.
            closeOpen(["datasets.replaceData"]);
            MeasuredLoad.confirm(this, app);
            tryVerify(() => settlements.length >= 2, 12000, "Both numbered loads settle");
            verify(second > first, "The nearby loads have independent receipts");
            compare(settlements, [[first, true], [second, true]], "Both requested inputs are kept");
            const keptNotices = backgroundMessages().slice(start);
            const after = [0, 1].map(index => Probe.rows(get(index).background).map(row => row.intensity.value));
            verify(after.every((values, index) => JSON.stringify(values) !== JSON.stringify(before[index])) &&
                   JSON.stringify(after[0]) !== JSON.stringify(after[1]), "The two inputs produce different new backgrounds");

            const cancelled = requestBackgroundReplacement(project, get(0), "second-replacement.xye");
            const options = findChild(app, "dataLoad.options");
            tryVerify(() => { settle(); return options?.opened; }, 5000, "The cancellable load reaches the visible options");
            click(options.standardButton(Dialog.Cancel));
            tryVerify(() => settlements.length === 3, 5000, "Cancel settles its own receipt");
            compare(settlements[2], [cancelled, false], "The third numbered load is cancelled");
            compare(get(0).dataFile, "first-replacement.xye", "Cancel keeps the first experiment's applied input");
            compare(Probe.rows(get(0).background).map(row => row.intensity.value), after[0], "Cancel keeps its applied background");
            compare(backgroundMessages().slice(start), keptNotices, "Cancellation adds no replacement or estimate notice");
            const expected = targets.map(name => "Loading new data replaced the background for " + name + ".");
            compare(keptNotices, expected, "Each load gives one exact replacement notice for its own dataset");
        } finally {
            project.calculatingChanged.disconnect(startSecond);
            project.dataLoadSettled.disconnect(record);
        }
    }

    function checkRefusal(chooser, data, family, project) {
        const experiment = project.currentExperiment;
        const oldInstrument = experiment.instrumentFile;
        const count = Probe.rows(Session.loadWarnings).length;
        const outcomes = [];
        const record = (id, loaded) => outcomes.push(loaded);
        project.dataLoadSettled.connect(record);
        try {
            choose(chooser, data.file, family, accept => accept());
            tryVerify(() => project.lastError !== "" || outcomes.includes(false)
                      || Probe.rows(Session.loadWarnings).length > count, 5000,
                      "The ordinary reader reaches an explicit refusal for this file");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
        compare(project.currentExperiment.instrumentFile, oldInstrument,
                "A refused file does not replace the experiment's instrument");
        verify(project.currentExperiment.calculationOnly,
               "A refused file publishes no measurements into the empty experiment");
    }
}
