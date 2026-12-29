// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import GsasDraftValidation 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "SaveOutcome.js" as SaveOutcome
import "UiInteraction.js" as Ui

GsasMeasuredSession {
    function chooseFiles(project, files, asSeries) {
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        const group = pageControl("group.experiments");
        // The separate series entry gave way to choosing an organization in the one files dialog.
        group.askDatasets(project.currentExperiment, files);
        let choice;
        tryVerify(() => {
            settle();
            choice = Probe.objectsNamed(app, "datasets.choice").find(item => item.opened);
            return !!choice;
        }, 8000, "The selected GSAS files reach the ordinary dataset choices");
        const organization = findChild(choice.contentItem, asSeries ? "datasets.series" : "datasets.separate");
        verify(organization?.visible, "The ordinary choices offer the requested data organization");
        if (!organization.checked)
            click(organization);
        const copy = findChild(choice.contentItem, "datasets.copy");
        verify(copy?.visible && copy.checked && !copy.enabled,
               "The ordinary GSAS choice copies all selected files into the project");
        compare(choice.asSeries, asSeries, "The selection has the requested data organization");
        compare(choice.asScan, false, "The chosen organization is not a single-pattern scan");
        const ok = choice.standardButton(Dialog.Ok);
        tryCompare(ok, "enabled", true, 8000, "The selected files are ready to start their measured-data load");
        click(ok);
    }

    function optionsPanel() {
        let panel;
        tryVerify(() => {
            settle();
            panel = findChild(app, "dataLoad.options");
            return panel?.opened;
        }, 10000, "The production window shows the missing calibration fields");
        return panel;
    }

    function fieldsByFile(panel, files) {
        const label = Session.label("instrument.calib_d_to_tof_linear");
        const title = field => field.parameter.shortPrettyName;
        const fields = panel.essentials.map(value =>
            findChild(panel.contentItem, "dataLoad.essential." + value.item)).filter(field =>
            field?.visible && !field.readOnly && title(field).includes(label));
        compare(fields.length, files.length, "Each selected experiment has exactly one editable DIFC field");
        const selected = files.map(file => fields.find(field => title(field).includes(file)));
        verify(selected.every(field => field) && new Set(selected).size === files.length,
               "The visible DIFC titles distinguish every file or copied group");
        return selected;
    }

    function changeVisibleField(field, value) {
        click(field);
        tryVerify(() => Ui.exposed(field) && field.activeFocus, 3000,
                  "The calibration field can be reached and focused in the scrolling list");
        verify(SettingsProof.type(field, String(value)), "The visible calibration field accepts real text input");
    }

    function check_large_difc_selection() {
        const project = prepare(false);
        project.askDataLoadOptions = true;
        const sources = gsasInput.large;
        const oldCount = project.experiments.count;
        const panel = findChild(app, "dataLoad.options");
        verify(panel !== null, "The application owns the measured-data options window");
        const calibration = Probe.objectsWithProperty(panel, "refusals").find(item => typeof item.checkAll === "function");
        verify(calibration !== undefined, "The options window holds the checked calibration fields");
        const initial = DraftValidationProbe.snapshot(project);
        let drafts = 0;
        const validated = () => ++drafts;
        calibration.refusalsChanged.connect(validated);
        try {
            MeasuredLoad.run(this, app, project, () => {
                chooseFiles(project, sources.map(source => source.url), false);
                const opened = optionsPanel();
                compare(opened, panel, "The options open in the application's original dialog");
                const fields = fieldsByFile(opened, sources.map(source => source.file));
                const afterOpen = DraftValidationProbe.snapshot(project);
                const filled = fields.filter(field => field.text.trim() !== "").length;
                compare(afterOpen.patterns - initial.patterns, filled,
                        "Opening validates each populated calibration pattern once at either selection size");
                verify(drafts > 0 && drafts <= 2,
                       "Opening refreshes the draft once or clears and refreshes it, regardless of selection size");
                compare(afterOpen.projectCopies, initial.projectCopies,
                        "Opening the calibration list makes no whole-project copy per preview");
                const first = fields[0];
                const last = fields[fields.length - 1];
                tryVerify(() => Ui.exposed(first) && !Ui.exposed(last), 3000,
                          "The laid-out form starts at the first field with its last field beyond the viewport");

                const beforeFirstEdit = drafts;
                changeVisibleField(first, sources[0].difc);
                const afterFirst = DraftValidationProbe.snapshot(project);
                compare(afterFirst.patterns - afterOpen.patterns, 1,
                        "One edit validates one pattern regardless of the number of selected files");
                compare(drafts - beforeFirstEdit, 1, "One edit refreshes the draft once");
                for (let index = 1; index < fields.length - 1; ++index)
                    fields[index].text = String(sources[index].difc);

                const beforeLast = DraftValidationProbe.snapshot(project);
                const beforeRefusal = drafts;
                changeVisibleField(last, -1);
                const refused = DraftValidationProbe.snapshot(project);
                compare(refused.patterns - beforeLast.patterns, 1,
                        "An invalid edit checks only the pattern that uses the edited value");
                compare(drafts - beforeRefusal, 1, "An invalid edit refreshes the draft once");
                const leaf = sources[sources.length - 1].file;
                verify(last.warned && fields.slice(0, -1).every(field => !field.warned),
                       "The refusal is attached only to the last file's field");
                verify(panel.essentialsRefusal.includes(leaf) && !panel.essentialsRefusal.includes(sources[0].file),
                       "The visible explanation names only the file with the invalid DIFC");
                compare(first.text, String(sources[0].difc), "The first field keeps the accepted edited value");
                verify(!panel.standardButton(Dialog.Ok).enabled && project.experiments.count === oldCount,
                       "The refused draft keeps the window open and publishes no experiment");

                changeVisibleField(last, sources[sources.length - 1].difc);
                const corrected = DraftValidationProbe.snapshot(project);
                compare(corrected.patterns - refused.patterns, 1, "Correcting the refusal checks its one pattern");
                compare(corrected.projectCopies, initial.projectCopies,
                        "Opening and editing the large list do not copy the whole project for validation");
                verify(!last.warned && panel.essentialsRefusal === "",
                       "Correcting the last field removes its own refusal");
            }, {uncheck: ["excludedRegions", "background", "scale"]});
        } finally {
            calibration.refusalsChanged.disconnect(validated);
        }

        compare(project.experiments.count, oldCount + sources.length,
                "The corrected load publishes one separate experiment per selected file");
        const expected = new Map(sources.map(source => [source.file, source]));
        for (const {experiment} of Probe.rows(project.experiments).slice(oldCount)) {
            const source = expected.get(experiment.dataFile);
            verify(source !== undefined, "Each published experiment names a distinct selected file");
            compare(experiment.instrument.parameterNamed("calib_d_to_tof_linear").value, source.difc,
                    "Every experiment retains the DIFC entered for its own file");
            compare(measured(experiment), source.rows, "Each file keeps its hand-calculated x, intensity and uncertainty");
            expected.delete(source.file);
        }
        compare(expected.size, 0, "Every selected file is verified after publication");
    }

    function check_series_difc() {
        const project = prepare(false);
        project.askDataLoadOptions = true;
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The joint series has its own project directory for native copies");
        const groups = gsasInput.groups;
        const files = [].concat(...Array.from(groups, group => group.points));
        MeasuredLoad.run(this, app, project, () => {
            chooseFiles(project, files.map(file => file.url), true);
            const panel = optionsPanel();
            const fields = fieldsByFile(panel, groups.map(group => group.points[0].file));
            for (let index = 0; index < groups.length; ++index)
                changeVisibleField(fields[index], groups[index].difc);
        }, {uncheck: ["excludedRegions", "background", "scale"]});
        SaveOutcome.verifySave(this, Session, () => Session.save(),
                               "The answered series and its native data copies can be saved");
        Session.closeProject();
        for (const file of files)
            verify(SettingsProof.remove(mailbox, file.file), "The saved series will no longer be able to read an original GSAS file");
        verify(Session.openProject(gsasInput.project), "The copied series reopens with its own data and calibration");
        const reopened = Session.project;
        verify(reopened.series, "The reopened project keeps the series of joint fits");
        // Loading formerly selected Sequential. The saved series starts in Single until chosen otherwise.
        compare(reopened.analysis.fittingMode, "single", "Loading and reopening the grouped scans retain Single");
        compare(reopened.seriesPointCount, 2, "Both copied joint points remain available");
        compare(reopened.bankLabels.length, 2, "The two copied groups remain separate");
        for (let point = 0; point < 2; ++point) {
            reopened.currentExperimentIndex = point;
            const expected = new Map(groups.map(group => [group.points[point].rows[0][0], group]));
            for (let bank = 0; bank < 2; ++bank) {
                reopened.currentBank = bank;
                let x;
                tryVerify(() => {
                    x = measured(reopened.currentExperiment)[0]?.[0];
                    return expected.has(x) && !reopened.calculating && Probe.datasetReady(reopened);
                }, 8000, "The selected copied point exposes the observations of its own group");
                const group = expected.get(x);
                observations(reopened, group.points[point].rows);
                // A saved fixed value keeps six significant digits, so 4230.125 reopens as 4230.13.
                const difc = reopened.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear").value;
                compare(Number(difc.toPrecision(6)), Number(group.difc.toPrecision(6)),
                        "Each copied group keeps its own entered DIFC at every point");
                expected.delete(x);
            }
            compare(expected.size, 0, "Both groups are verified at the selected point");
        }
    }
}
