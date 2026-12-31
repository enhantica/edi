// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "../../unit/app/RenderedTable.js" as Render
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "LoadDialogChoices"
    when: windowShown
    property var app
    property url location
    property bool oldAsk
    readonly property url series: Probe.repoUrl("tests/fixtures/online_links/series.h5")

    Component {
        id: application
        Main { width: 1440; height: 900; visible: true }
    }

    function init() {
        oldAsk = Preferences.askDataLoadOptions;
        Preferences.askDataLoadOptions = true;
        location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/table_display"));
        verify(Session.openProject(location), "The input is a private calibrated powder project");
        app = application.createObject(null);
        verify(app !== null, "The dialogs belong to the production application window");
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "All pages finish their initial layout");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        Preferences.askDataLoadOptions = oldAsk;
    }

    function openDialog(name) {
        return Probe.objectsWithProperty(app, "objectName").find(item => item.objectName === name && item.opened);
    }

    function dialog(name) {
        let popup;
        tryVerify(() => (popup = openDialog(name)) !== undefined, 6000, "The real load route shows " + name);
        verify(waitForPolish(popup.contentItem), "The production dialog has finished laying out its choices");
        return popup;
    }

    function experiments() {
        const group = Ui.find(Ui.page(app), "group.experiments", true);
        verify(group !== null, "The Experiment sidebar provides its production load entry point");
        return group;
    }

    function click(item) {
        verify(item !== null && item.visible && item.enabled && item.width > 0 && item.height > 0,
               "The visible dialog control accepts pointer input");
        mouseClick(item, item.width / 2, item.height / 2);
    }

    function patternChoices() {
        experiments().loadDataFile(Session.project.currentExperiment, series);
        return dialog("datasets.fileSeries");
    }

    function datasetChoices(names) {
        for (const name of names)
            verify(SettingsProof.write(location, name, "20 10 1\n40 12 1\n60 11 1\n"),
                   "The multi-file dialog receives a real one-pattern input: " + name);
        const files = names.map(name => SettingsProof.childUrl(location, name));
        experiments().askDatasets(Session.project.currentExperiment, files);
        const popup = dialog("datasets.choice");
        const open = Probe.objectsNamed(app, "datasets.choice").filter(candidate => candidate.opened);
        compare(open.length, 1, "Several local files produce exactly one organization dialog");
        return popup;
    }

    function origin(item, root) {
        return item.mapToItem(root, item.leftPadding ?? 0, 0);
    }

    function layout(popup, count, ids, notes, copyName) {
        const root = popup.contentItem;
        const buttons = ids.map(id => findChild(root, id));
        verify(buttons.every(button => button !== null), "The dialog exposes every approved choice");
        const copy = findChild(root, copyName);
        verify(copy !== null, "The dialog reserves one shared copy checkbox for its choices");
        const assertNotes = selected => {
            verify(copy.visible && copy.text === "Copy data into the project",
                   "The shared copy question stays visible for " + selected);
            const items = Render.descendants(root);
            const names = buttons.map(button => button.text);
            const repeatedCount = new RegExp("\\b" + count + "\\s+(?:patterns|datasets|files)\\b", "i");
            verify(names.every(label => !repeatedCount.test(label)),
                   "The requested file or pattern count appears only in the dialog title");
            for (const [index, prefix] of notes) {
                const note = items.find(item => typeof item.text === "string" && item.text.startsWith(prefix));
                verify(note !== undefined && note.visible && note.opacity === 1 && note.width > 0 && note.height > 0,
                       "Every approved description stays visible while selecting " + selected + ": " + prefix);
                // Descriptions formerly used disabled ink. The readable hint role is textSecondary.
                compare(String(note.color), String(Style.Colors.textSecondary),
                        "The description uses the shared enabled hint colour");
                const choice = buttons[index];
                const choiceText = origin(choice.contentItem, root);
                const noteText = origin(note, root);
                const choiceBottom = choice.mapToItem(root, 0, choice.height).y;
                const next = index + 1 < buttons.length ? buttons[index + 1] : copy;
                const nextTop = next.mapToItem(root, 0, 0).y;
                verify(Math.abs(choiceText.x - noteText.x) <= 1,
                       "The description starts at the same horizontal position as its own choice label");
                verify(noteText.y >= choiceBottom - 1 && noteText.y + note.height <= nextTop + 1,
                       "The description sits directly under its own choice and before the next control");
                verify(!repeatedCount.test(note.text), "The description does not repeat the title's count");
            }
        };
        const before = popup.height;
        for (const choice of buttons) {
            click(choice);
            tryCompare(choice, "checked", true, 2000, "Pointer input selects the intended load choice");
            verify(waitForPolish(root), "The selected choice and its descriptions are laid out");
            assertNotes(choice.text);
            compare(popup.height, before, "Changing the choice preserves the actual dialog height");
        }
    }

    function test_pattern_choice_layout() {
        const popup = patternChoices();
        compare(popup.title, "Load 43802 patterns as", "The title holds the pattern count from the authored NeXus shape");
        const all = findChild(popup.contentItem, "datasets.fileSeries.all");
        // A multi-pattern file keeps its first-pattern choice but names the whole-file layout.
        compare(all.text, "One experiment, the patterns as a scan",
                "The first choice describes the scan without naming a fitting mode");
        layout(popup, 43802, ["datasets.fileSeries.all", "datasets.fileSeries.first"],
               [[0, "For a sequential fit: each pattern is a point of the scan."],
                [1, "The experiment gets the first pattern in the file."]], "datasets.fileSeries.copy");
        popup.reject();
    }

    function test_dataset_choice_layout() {
        const popup = datasetChoices(["run01_bank1.xye", "run01_bank2.xye", "run02_bank1.xye", "run02_bank2.xye"]);
        compare(popup.title, "Load 4 datasets as", "The title names the four independently supplied files");
        // Before: fit-mode labels with instructions under each radio. After: organization labels alone.
        const root = popup.contentItem;
        const buttons = ["separate", "scan", "series"].map(key => findChild(root, "datasets." + key));
        verify(buttons.every(button => button?.visible), "The shared dialog exposes every organization choice");
        compare(buttons.map(button => button.text),
                ["One experiment per file", "One experiment, the files as a scan",
                 "One experiment per file name pattern, each a scan"],
                "The organization labels describe the fate of the files");
        const [separate, scan, seriesChoice] = buttons;
        const groups = findChild(root, "datasets.series.groups");
        verify(groups !== null, "The datasets dialog has a grouping preview under the series choice");
        verify(!groups.visible, "The preview is hidden when the dialog opens on separate experiments");
        const compactHeight = popup.height;
        for (const button of [separate, scan, seriesChoice, separate]) {
            click(button);
            tryCompare(button, "checked", true, 2000, "Pointer input selects the intended organization");
            verify(waitForPolish(root), "The dialog finishes layout after choosing an organization");
            const labels = Render.descendants(root).filter(item => item.visible && item.opacity > 0 &&
                                                                  typeof item.text === "string");
            verify(!labels.some(item => /^(?:Each file becomes|First fit the template|Each experiment shows|Analysis starts)/.test(item.text)),
                   "No fitting instructions or extra Analysis note appear under the organization choices");
            if (button === seriesChoice) {
                tryVerify(() => groups.visible && groups.opacity > 0 && groups.text.includes("2 points, 2 experiments:"),
                          4000, "The series choice shows the two points in each of the two authored file patterns");
                tryVerify(() => popup.height > compactHeight, 2000, "The dialog grows to fit the grouping preview");
            } else {
                verify(!groups.visible, "Separate experiments and a single scan hide the grouping preview");
                tryCompare(popup, "height", compactHeight, 2000, "Without the preview the dialog uses its compact height");
            }
        }
        const copy = findChild(root, "datasets.copy");
        verify(copy?.visible && copy.text === "Copy data into the project", "Local files share one storage choice");
        popup.reject();
    }

    function test_refused_series_keeps_the_reason() {
        const popup = datasetChoices(["point01.xye", "point02.xye"]);
        const root = popup.contentItem;
        const groups = findChild(root, "datasets.series.groups");
        verify(groups !== null, "The datasets dialog has a grouping preview under the series choice");
        verify(!groups.visible, "The refusal preview is hidden when the dialog opens on separate experiments");
        const compactHeight = popup.height;
        const seriesChoice = findChild(root, "datasets.series");
        for (const id of ["datasets.scan", "datasets.separate"]) {
            click(seriesChoice);
            tryCompare(seriesChoice, "checked", true, 2000, "Pointer input selects the series organization");
            tryVerify(() => groups.visible && groups.opacity > 0 && groups.height > 0 &&
                      /do not split into one pattern per experiment/.test(groups.text),
                      4000, "The series choice gives the refusal reason room and explains the single name pattern");
            verify(!popup.standardButton(Dialog.Ok).enabled, "The invalid series cannot be accepted");
            tryVerify(() => popup.height > compactHeight, 2000, "The dialog grows to fit the refusal reason");

            click(findChild(root, id));
            tryCompare(groups, "visible", false, 2000, "Another choice hides the refusal preview");
            verify(popup.standardButton(Dialog.Ok).enabled, "Another choice can proceed with these files");
            tryCompare(popup, "height", compactHeight, 2000, "Hiding the refusal restores the compact dialog height");
        }
        popup.reject();
    }

    function test_one_pattern_asks_about_copy_in_measured_dialog() {
        const file = Probe.repoUrl("tests/fixtures/online_sources/three_points.xye");
        const project = Session.project;
        const before = project.experiments.count;
        verify(project.createExperiment(), "The single-pattern storage question starts at an empty experiment");
        compare(project.experiments.count, before + 1, "The load gets a newly created experiment");
        const target = project.currentExperiment;
        verify(target && target.calculationOnly === true && target.dataFile === "",
               "The new target has no measurements to replace");
        experiments().loadDataFile(target, file);
        const options = dialog("dataLoad.options");
        verify(openDialog("datasets.choice") === undefined && openDialog("datasets.fileSeries") === undefined,
               "A one-pattern file needs no dataset organization dialog");
        const copy = findChild(options.contentItem, "dataLoad.copy");
        verify(copy !== null && copy.visible && copy.enabled,
               "The single-pattern Load measured data dialog still asks where to store the data");
        options.reject();
    }

    function measured() {
        return Probe.rows(Session.project.currentExperiment.pattern)
                    .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }

    function firstPattern(copyData) {
        const popup = patternChoices();
        click(findChild(popup.contentItem, "datasets.fileSeries.first"));
        const copy = findChild(popup.contentItem, "datasets.fileSeries.copy");
        verify(copy !== null && copy.visible && copy.enabled,
               "First pattern only offers the shared storage question before accepting");
        if (copy.checked !== copyData)
            click(copy);
        compare(copy.checked, copyData, "The first-pattern route takes the selected storage policy");
        click(popup.standardButton(Dialog.Ok));
        click(dialog("datasets.replaceData").standardButton(Dialog.Ok));
        const options = dialog("dataLoad.options");
        const repeated = findChild(options.contentItem, "dataLoad.copy");
        verify(repeated === null || !repeated.visible, "Load measured data does not ask the same storage question again");
        click(options.standardButton(Dialog.Ok));
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project) &&
                  measured().length === 2000, 10000, "Exactly the authored first NeXus pattern finishes loading");
        const rows = measured();
        compare(rows[0][0], 10, "The first pattern starts at the authored lower two-theta bound");
        compare(rows[rows.length - 1][0], 140, "The first pattern ends at the authored upper two-theta bound");
        const model = "experiments/" + Session.project.currentExperiment.name + ".edi";
        verify(Session.save(), "The real project save accepts the chosen first-pattern storage mode: " + Session.lastError);
        const saved = SettingsProof.text(location, model);
        verify(saved.length > 0, "Save produced the addressed experiment document");
        return {rows, saved};
    }

    function reopen(result) {
        Session.closeProject();
        verify(Session.openProject(location), "The stored first-pattern project reopens");
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project) &&
                  measured().length === result.rows.length, 10000,
                  "Reopen publishes the same number of observations from the first pattern");
        compare(measured(), result.rows, "Save and reopen preserve the exact first-pattern observations");
    }

    function test_first_pattern_copied_into_project() {
        const result = firstPattern(true);
        const path = result.saved.match(/^_data_source\.path\s+([^\n]+)$/m);
        const internal = path === null ? "" : path[1].trim().replace(/^['"]|['"]$/g, "");
        const embedded = path === null && result.saved.includes("_data.intensity_meas");
        const copied = internal !== "" && !internal.startsWith("/") && !internal.includes("..") &&
                       !internal.includes(":") && SettingsProof.fileObservation(location, internal).exists;
        verify(embedded || copied, "The saved experiment keeps its observations within the project");
        reopen(result);
    }

    function test_first_pattern_linked_to_external_file() {
        const result = firstPattern(false);
        const path = result.saved.match(/^_data_source\.path\s+([^\n]+)$/m);
        verify(path !== null && path[1].includes("tests/fixtures/online_links/series.h5"),
               "The saved experiment links to the original external NeXus file");
        verify(!result.saved.includes("_data.intensity_meas"),
               "A linked first pattern does not also save duplicated measured observations");
        reopen(result);
    }
}
