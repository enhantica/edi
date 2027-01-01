// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/SaveOutcome.js" as SaveOutcome
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/RenderedTable.js" as Render

TestCase {
    id: test
    name: "RoughnessNotice"
    when: windowShown
    required property url mailbox
    property var inputs
    property var window
    Component { id: application; Main {} }

    function initTestCase() {
        const input = SettingsProof.fileObservation(mailbox, "input.json");
        verify(input.exists, "The app receives the independently authored smooth project");
        inputs = JSON.parse(input.text);
        Preferences.engineThreads = 1;
        window = application.createObject(null, {visible: true, width: 1400, height: 900});
        verify(window !== null, "The production window displays the fit and its messages");
        window.requestActivate();
    }

    function cleanupTestCase() {
        Session.closeProject();
        window.quitting = true;
        window.visible = false;
        window.destroy();
    }

    function coefficientWarnings() {
        // A fit names the item of its bank, an opened file the parameter: bank.surface_roughness.pitschke_a.
        return Probe.rows(Session.loadWarnings).map(row => String(row.message)).filter(text =>
            /(?:\b_|\bbank\.)surface_roughness\.pitschke_a/.test(text) && /range/.test(text));
    }

    function open(location) {
        verify(Session.openProject(location), "The authored project opens: " + Session.lastError);
        tryVerify(() => Session.project !== null && Session.project.readyForEdit()
                  && !Session.project.calculating, 12000,
                  "Opening finishes calculation before inspecting the messages");
    }

    function saveFitAs(source, destination) {
        tryVerify(() => ["results.csv", "results_experiments.csv"].every(name => {
            const record = SettingsProof.fileObservation(source, "analysis/" + name);
            return record.exists && record.text !== "";
        }), 5000, "The fit publishes its result tables before starting the save");
        SaveOutcome.verifySave(this, Session, () => {
            let saved = false;
            let resolved = false;
            tryVerify(() => {
                if (resolved) return true;
                Session.setNextSaveData("linked");
                saved = Session.saveProjectAs(destination, false, false);
                resolved = saved || Session.saveGoesOn() ||
                    Session.lastError !== "The project cannot be saved while a fit is being finished";
                return resolved;
            }, 5000, "The fit publisher releases Save As after its records are written");
            return saved;
        }, "Save As publishes the fit outcome");
        tryCompare(Session.project, "modified", false, 5000, "The retained fit is saved before reopening");
    }

    function verifySignedStatus() {
        const fit = Session.project.fit;
        tryVerify(() => !fit.running && fit.outcome !== "", 10000,
                  "The fit's retained outcome is available");
        verify(fit.outcome !== "success", "The app cannot call the signed result successful");
        AppState.open(AppState.Page.Analysis);  // the status bar shows no outcome on Home
        tryVerify(() => {
            const status = findChild(window, "statusBar.fit.outcome");
            return status && status.visible &&
                /not.physical|negative.surface.roughness/i.test(status.valueText + " " + status.meaning);
        }, 5000, "The rendered status names the physical reason");
    }

    function checkSignedFit() {
        Session.closeProject();
        open(inputs.signed);
        const fit = Session.project.fit;
        tryCompare(fit, "available", true, 10000, "The independently signed fit can run");
        fit.start();
        verifySignedStatus();
        tryVerify(() => Session.project.readyForEdit(), 8000, "The signed fit has published its edits");
        const before = signedWarnings();
        verify(before.length > 0, "Messages has reported the already known negative calculation");
        SaveOutcome.verifySave(this, Session, () => Session.save(), "Ordinary Save writes the known signed fit");
        compare(signedWarnings(), before, "Ordinary Save repeats no already reported calculation warning");
        saveFitAs(inputs.signed, inputs.signedSaved);
        compare(signedWarnings(), before, "Save As repeats no already reported calculation warning");
        const record = SettingsProof.text(inputs.signedSaved, "analysis/analysis.edi");
        verify(/_fit_result\.success\s+false/i.test(record), "The saved fit is unsuccessful");
        verify(/_fit_result\.stopping_rule\s+negative_surface_roughness/.test(record),
               "The saved fit names the reason before reopen");
        Session.closeProject();
        open(inputs.signedSaved);
        verifySignedStatus();
    }

    function checkFailedOpenKeepsWarnings() {
        const signed = Session.project;
        const warnings = signedWarnings();
        verify(warnings.length > 0, "The current project has a negative roughness warning before opening fails");
        verify(!Session.openProject(SettingsProof.childUrl(mailbox, "missing-project")),
               "The replacement fails to open");
        compare(Session.project, signed, "The failed load keeps the current project");
        compare(signedWarnings(), warnings, "The failed load keeps the current project's roughness warnings");
    }

    function startSingleDatasetFit(project, index) {
        const fit = project.fit;
        project.currentExperimentIndex = index;
        tryVerify(() => project.currentExperimentIndex === index && project.readyForEdit(), 8000,
                  "The chosen dataset finishes loading before changing the fitting mode");
        project.analysis.fittingMode = "single";
        compare(project.analysis.fittingMode, "single", "The project accepts the Single mode");
        tryVerify(() => project.readyForEdit() && fit.available, 8000,
                  "The chosen dataset admits the single fit");
        let startedScan;
        const observe = () => {
            if (fit.running)
                startedScan = fit.scanning;
        };
        fit.runningChanged.connect(observe);
        try {
            fit.start();
            tryVerify(() => startedScan !== undefined, 8000, "A new fit starts on the chosen dataset");
        } finally {
            fit.runningChanged.disconnect(observe);
        }
        compare(startedScan, false, "Fit runs on the chosen dataset alone");
    }

    function checkCompletedScanRelink(project, input) {
        const fit = project.fit;
        const outcomes = () => Probe.rows(project.datasets).map(row => [row.name, row.fitOutcome]);
        const results = () => Probe.rows(fit.results).map(row => [row.metric, row.value, row.outcome]);
        const summary = () => results().filter(row => row[0] !== "Fitting time");
        const finalChi = () => fit.goodnessOfFit.split("→").pop().trim();
        AppState.open(AppState.Page.Analysis);
        let status;
        tryVerify(() => {
            status = findChild(window, "statusBar.fit.outcome");
            return status && status.visible && status.outcome === "notPhysical";
        }, 5000, "The completed scan displays its physical failure in the status bar");
        const before = outcomes();
        const scanSummary = summary();
        compare(status.valueText, "Not physical", "The completed scan starts with current results");
        const ledger = SettingsProof.text(input.location, "analysis/results.csv");
        verify(before.every(row => row[1] !== "") && ledger.length > 0,
               "Both completed scan rows are visible and recorded");

        const healthy = before.findIndex(row => row[1] !== "notPhysical");
        verify(healthy >= 0, "One completed dataset has a physical fit");
        startSingleDatasetFit(project, healthy);
        tryVerify(() => !fit.running && project.readyForEdit() && !fit.scanSummary
                  && fit.iterations !== "" && fit.outcome !== "" && fit.outcome !== "notPhysical", 12000,
                  "The selected dataset acquires a recorded single fit of its own");
        const single = [fit.outcome, fit.iterations];
        const singleChi = finalChi();
        const singleRows = results();
        verify(singleChi !== "" && singleRows.length > 0,
               "The single fit displays its final chi-square and Fit Results before relinking");

        function verifyScan(message) {
            tryVerify(() => project.readyForEdit() && fit.scanSummary && fit.outOfDate
                      && status.visible, 8000, message);
            compare(fit.outcome, "notPhysical", "The restored scan keeps its physical failure");
            compare(status.valueText, "Outdated", "The earlier scan is marked outdated after the Single edit");
            compare(summary(), scanSummary, "The restored scan keeps its Fit Results summary");
            compare(outcomes(), before, "The restored scan keeps both dataset outcomes");
            compare(SettingsProof.text(input.location, "analysis/results.csv"), ledger,
                    "The stored scan rows survive byte for byte");
        }

        verify(project.setDataFolder(input.relinkFolder), "The same folder is linked again after the single fit");
        verifyScan("Relinking restores the completed scan summary, status and dataset outcomes");
        verify(project.canUndo, "The same-folder relink leaves an Undo step");
        project.undo();
        tryVerify(() => project.readyForEdit() && project.currentExperimentIndex === healthy
                  && !fit.scanSummary && fit.outcome === single[0] && fit.iterations === single[1], 8000,
                  "Undo restores the selected dataset's single fit");
        compare(finalChi(), singleChi, "Undo restores the single fit's final chi-square");
        compare(results(), singleRows, "Undo restores the single fit's Fit Results rows");
        verify(project.canRedo, "Undo makes the same link available to Redo");
        project.redo();
        verifyScan("Redo restores the completed scan summary, status and dataset outcomes");
    }

    function test_read_opposite_scan_outcomes() {
        for (const input of inputs.scans) {
            Session.closeProject();
            open(input.location);
            const project = Session.project;
            verify(project.scan, "The app reader opens the actual saved scan");
            compare(project.fit.outcome, "notPhysical",
                    "Opening the persisted scan retains the overall physical failure");
            const rows = Probe.rows(project.fit.results);
            const overall = rows.find(row => row.metric === "Overall status");
            verify(overall, "Fit Results shows the scan's overall status");
            compare(overall.outcome, "notPhysical", "Fit Results reads the unsuccessful scan outcome from disk");
            const outcomes = Probe.rows(project.datasets);
            compare(outcomes.length, 2, "The experiment selector lists both saved datasets");
            compare(outcomes.filter(row => row.fitOutcome === "notPhysical").map(row => row.name),
                    [input.signedPoint], "Only the named signed dataset carries the physical failure");
            verify(outcomes.every(row => row.fitted && row.fitOutcome !== ""),
                   "The experiment selector carries a recorded outcome for both datasets");
            const quality = rows.find(row => /goodness.of.fit range/i.test(String(row.metric)));
            verify(quality, "The scan reader separately labels the quality range over both points");
            const bounds = String(quality.value).split("–").map(Number);
            compare(bounds.length, 2, "The app keeps distinct goodness of fit values for both points");
            for (let index = 0; index < 2; ++index)
                fuzzyCompare(bounds[index], input.quality[index], 0.006,
                             "The reopened summary retains the corresponding quality bound");
            if (input.relinkFolder !== undefined)
                checkCompletedScanRelink(project, input);
            for (let point = 0; point < 2; ++point) {
                project.currentExperimentIndex = point;
                tryVerify(() => {
                    const row = Probe.rows(project.currentExperiment.background)[0];
                    return project.currentExperimentIndex === point &&
                           project.readyForEdit() && row && row.intensity &&
                           Math.abs(row.intensity.value - (9 + point)) < 0.005;
                }, 8000, "Each requested scan point restores its own fitted coefficient");
            }
        }
    }

    function fit_non_template_dataset(location) {
        open(location);
        const project = Session.project;
        verify(project.scan, "The project has the two real scan datasets");
        const index = Probe.rows(project.datasets).findIndex(row => row.name === "negative-02");
        verify(index >= 0, "The second dataset is in the experiment selector");
        verify(index !== project.templateIndex, "The fit is of a dataset other than the template");
        project.includeDataOnSave = "linked";
        startSingleDatasetFit(project, index);
        let dataset;
        tryVerify(() => {
            dataset = Probe.rows(project.datasets)[index];
            return !project.fit.running && !project.fit.scanSummary && dataset.fitted && dataset.fitOutcome !== ""
                   && dataset.fitOutcome !== "notPhysical";
        }, 12000, "The selected dataset actually acquires its own physical fit outcome");
        SaveOutcome.verifySave(this, Session, () => Session.save(), "Save writes the dataset fit");
        return {name: dataset.name, outcome: dataset.fitOutcome};
    }

    function test_save_single_dataset_fit() {
        const earlier = fit_non_template_dataset(inputs.fitOwnerHandoff);
        verify(Probe.appendNotes(SettingsProof.childUrl(mailbox, "earlier.jsonl"),
                                 JSON.stringify(earlier) + "\n"),
               "The app records the exact earlier dataset outcome for the reopen check");
    }

    function test_reopen_historical_dataset_fit() {
        open(inputs.fitOwnerHandoff);
        const project = Session.project;
        const earlier = inputs.earlier;
        const dataset = Probe.rows(project.datasets).find(row => row.name === earlier.name);
        verify(dataset && dataset.fitted, "The historical dataset still has its saved fit");
        compare(earlier.outcome, "success", "The fixture converges so it was eligible for a chart point");
        compare(dataset.fitOutcome, earlier.outcome, "The saved dataset keeps its own outcome");
        verify(!dataset.isTemplate, "The reopened project holds a different dataset");

        Ui.click(test, Probe, window, "appBar.tab.analysis");
        Ui.click(test, Probe, window, "mainArea.tab.evolution");
        const evolution = project.evolution;
        evolution.xMode = 1;
        const parameters = Probe.rows(evolution.parameters);
        const background = parameters.findIndex(row => row.name === "bank.background.constant.intensity");
        verify(background >= 0, "The chart offers the fitted background parameter");
        evolution.currentParameter = background;
        compare(evolution.count, 0, "Evolution cannot plot the saved values as the other dataset's fit");
        verify(!evolution.fitted, "The historical fit supplies no drawable Evolution values");
        let note;
        tryVerify(() => {
            note = findChild(Ui.page(window), "evolution.outOfDate");
            return !!note;
        }, 5000, "The selected Evolution chart mounts its notice label");
        verify(!String(note.text).includes("as fitted"),
               "Evolution no longer labels a plot of the unchecked values");

        const qualification = earlier.name + ".xye, not checked on the saved values";
        verify(project.fit.status.includes(qualification),
               "The fitted status names whose numbers they are and says they are unchecked");
        let status;
        tryVerify(() => {
            status = findChild(window, "statusBar.fit.outcome");
            return status && status.visible;
        }, 5000, "The reopened project displays the saved outcome");
        compare(status.valueText, "Success, not checked",
                "The visible historical outcome qualifies the successful fit");
        verify(status.ToolTip.text.includes(qualification),
               "The status-bar tooltip names the dataset and qualifies its saved values");
    }

    function verify_no_fit(names, message) {
        tryVerify(() => {
            const project = Session.project;
            if (!project || !project.readyForEdit())
                return false;
            const rows = Probe.rows(project.datasets);
            return rows.length === names.length
                && rows.every((row, index) => row.name === names[index]
                                             && !row.fitted && row.fitOutcome === "")
                && project.fit.outcome === "";
        }, 8000, message);
    }

    function test_relink_clears_the_project_fit() {
        for (const input of inputs.relinkCases) {
            const earlier = fit_non_template_dataset(input.project);
            const project = Session.project;
            const names = Probe.rows(project.datasets).map(row => row.name);
            compare(names.length, 2, "Both data points exist before choosing a folder");
            const changed = input.locate ? project.locateDataFolder(input.folderUrl)
                                         : project.setDataFolder(input.folderPath);
            verify(changed, "The production " + input.action + " accepts the data folder");
            verify_no_fit(names, input.action + " clears the project and dataset fit outcomes");
            if (input.action === "link-same") {
                verify(project.canUndo, "The same-folder relink leaves an Undo step");
                project.undo();
                tryVerify(() => {
                    const row = Probe.rows(project.datasets).find(dataset => dataset.name === earlier.name);
                    return project.readyForEdit() && row && row.fitted && row.fitOutcome === earlier.outcome;
                }, 8000, "Undo restores the single fit on its original non-template dataset");
                verify(project.setDataFolder(input.folderPath), "The same folder can be linked again after Undo");
                verify_no_fit(names, "Relinking after Undo clears the restored fit again");
            }
            SaveOutcome.verifySave(this, Session, () => Session.save(), "Save writes the cleared fit");
            Session.closeProject();
            open(input.project);
            verify_no_fit(names, input.action + " remains not fitted after reopening");
            Session.closeProject();
        }
    }

    function test_reopen_after_ordinary_fit() {
        open(inputs.fitOwnerHandoff);
        const dataset = Probe.rows(Session.project.datasets).find(row => row.name === inputs.earlier.name);
        verify(dataset, "The earlier dataset remains in the reopened experiment selector");
        verify(dataset.fitOutcome === "" || dataset.fitOutcome === inputs.earlier.outcome,
               "The earlier dataset cannot acquire the later ordinary project's physical failure");
    }

    function test_scan_templates_ignore_project_fit() {
        for (const input of inputs.projectFitTemplates) {
            Session.closeProject();
            open(input.location);
            const project = Session.project;
            verify(project.scan, "The production app presents the newly declared scan");
            const datasets = Probe.rows(project.datasets);
            compare(datasets.length, 2, "Both real datasets appear in the experiment selector");
            const template = datasets.find(row => row.isTemplate);
            verify(template, "The selected template has a selector row of its own");
            compare(template.name, input.template, "The app lists the requested start dataset");
            for (const dataset of datasets) {
                verify(!dataset.fitted, "No dataset has had a fit run: " + dataset.name);
                compare(dataset.fitOutcome, "", "The project fit does not badge " + dataset.name);
            }

            const evolution = project.evolution;
            evolution.xMode = 1;
            const parameters = Probe.rows(evolution.parameters);
            const displacement = parameters.findIndex(row => String(row.name).endsWith(".adp_iso"));
            verify(displacement >= 0, "Evolution offers the displacement fitted in the ordinary project");
            evolution.currentParameter = displacement;
            verify(!evolution.fitted, "Evolution has no fitted dataset under the new scan");
            compare(evolution.count, 0, "The ordinary fitted value is not plotted at the template");
        }
    }

    function test_selector_owners() {
        const input = inputs.readers;
        open(input.banks);
        let rows = Probe.rows(Session.project.experiments);
        const failed = rows.find(row => row.name === "bank");
        const healthy = rows.find(row => row.name === "reference");
        verify(failed && healthy, "The experiment selector shows both recorded banks");
        compare(failed.fitOutcome, "notPhysical", "Only the failed bank owns the physical refusal");
        verify(healthy.fitted && healthy.fitOutcome !== ""
               && healthy.fitOutcome !== "notPhysical", "The healthy bank shows its own result");

        for (const legacy of [input.legacy, input.legacySaved]) {
            Session.closeProject();
            open(legacy);
            rows = Probe.rows(Session.project.experiments);
            const start = rows.find(row => row.isTemplate);
            verify(start, "The older scan's template still appears after reopening");
            compare(start.fitOutcome, "", "The older scan record does not become a Single badge");
            verify(!start.fitted, "The template stays unfitted with no available scan rows");
        }

        Session.closeProject();
        open(input.bankGroup);
        const dataset = Probe.rows(Session.project.datasets).find(row => row.name === "paired");
        verify(dataset && dataset.banked, "The real selector groups both saved bank blocks");
        const banks = Probe.rows(Session.project.banks);
        compare(banks.length, 2, "Both independently recorded banks belong to the same dataset");
        compare(banks[0].experiment.fitOutcome, "maxIterations", "The earlier bank keeps its iteration limit");
        compare(banks[1].experiment.fitOutcome, "notPhysical", "The later bank keeps its physical failure");
        compare(dataset.fitOutcome, "notPhysical", "The banked dataset shows the physical failure over a limit");
        compare(Probe.rows(Session.project.experimentGroups)[0].fitOutcome, "notPhysical",
                "The experiment group also preserves the more serious physical failure");
    }

    function test_reopened_parametric_series_results() {
        const input = inputs.seriesResults;
        open(input.series);
        Ui.click(test, Probe, window, "appBar.tab.analysis");
        let button;
        tryVerify(() => {
            button = findChild(window, "statusBar.fit.outcome");
            return button && button.visible && button.clickable;
        }, 5000, "The saved series offers its actual result window");
        button.clicked();
        let table;
        tryVerify(() => {
            const dialog = Probe.visibleDialogs(window).find(item =>
                ["fit.results", "statusBar.fitResults"].includes(item.objectName));
            table = dialog && findChild(dialog.contentItem, "fit.results.list");
            return table && table.visible && table.count > 0;
        }, 5000, "The actual saved-series results window shows its metric table");
        const measures = input.measures;
        const rows = Probe.rows(Session.project.fit.results);
        const expected = [
            [/iterations/i, measures.iterations, false],
            [/observations|(?:data )?points/i, measures.observations, false],
            [/free parameters/i, measures.free, false],
            [/reduced.*(?:χ²|chi)|goodness of fit/i, measures.quality, true]
        ];
        for (const [label, value, rounded] of expected) {
            const metrics = rows.filter(row => label.test(String(row.metric))
                && /^[-+0-9.eE]+$/.test(String(row.value)));
            compare(metrics.length, 1, "The saved series publishes a unique number for " + label);
            const shown = String(metrics[0].value);
            const [mantissa, exponent = "0"] = shown.toLowerCase().split("e");
            const decimals = (mantissa.split(".")[1] || "").length;
            const tolerance = rounded ? 0.500001 * Math.pow(10, Number(exponent) - decimals) : 0;
            verify(Math.abs(Number(shown) - value) <= tolerance,
                   "The shown value belongs to the saved series at its shown precision");
        }
        verify(!rows.some(row => row.metric !== "Rwp range" && /\bRwp\b|R.w.p./i.test(String(row.metric))),
               "A whole-series window does not show a point's Rwp as its own");
    }

    function captureExport(operation, label) {
        const writer = Session.project.patternExport;
        let written = "";
        let refused = "";
        const onSaved = message => written = message;
        const onFailed = message => refused = message;
        writer.saved.connect(onSaved);
        writer.failed.connect(onFailed);
        try {
            operation(writer);
            tryVerify(() => written !== "" || refused !== "", 12000,
                      "The actual pattern or structure writer publishes its terminal outcome");

            verify(Probe.appendNotes(SettingsProof.childUrl(mailbox, "handoffs.jsonl"),
                                     JSON.stringify({label, written, refused}) + "\n"),
                   "The app export response is available beside the user's artifact");
        } finally {
            writer.saved.disconnect(onSaved);
            writer.failed.disconnect(onFailed);
        }
    }

    function test_signed_pattern_and_structure_handoff() {
        for (const input of inputs.exports) {
            Session.closeProject();
            open(input.location);
            if (input.scan) {
                tryVerify(() => Session.project.scan, 5000,
                          "The actual experiment reader opened the signed scan");
                Session.project.currentExperimentIndex = 0;
                tryVerify(() => Session.project.readyForEdit(), 8000,
                          "The actual scan dataset finishes its shown calculation");
            }
            if (["masked", "rounded"].includes(input.label)) {
                compare(Session.project.fit.outcome, "notPhysical",
                        "The original fit failure remains available to the exporter");
                verify(signedWarnings().length === 0,
                       "The shown calculation no longer has the inverted reflection");
                const rows = Probe.rows(Session.project.currentExperiment.pattern);
                verify(rows.some(row => Number.isFinite(row.intensityCalc)),
                       "The masked calculation still has samples available for export");
            }
            captureExport(writer => {
                if (writer.captureShown() !== "")
                    writer.saveShown(input.pattern);
            }, input.label + "-shown");
            if (input.scan)
                captureExport(writer => writer.saveAll(input.batch, writer.planAll()),
                              input.label + "-batch");
            if ((!input.scan && input.fitted) || input.label === "mixed")
                captureExport(writer => writer.saveStructure(input.structure),
                              input.label + "-structure");
        }
        checkLiveHandoffs();
    }

    function checkLiveHandoffs() {
        Session.closeProject();
        open(inputs.live.source);
        const project = Session.project;
        project.currentExperimentIndex = 0;
        tryVerify(() => project.readyForEdit(), 8000, "The retained failed point is shown");
        const fit = project.fit;
        tryCompare(fit, "continuable", true, 8000, "The second point is a real scan gap");
        let witnessed = false;
        const exportWhileRunning = () => {
            if (!fit.running || witnessed)
                return;
            witnessed = true;
            captureExport(writer => {
                verify(fit.running, "The pattern export is requested while the scan is running");
                writer.saveShown(inputs.live.pattern);
            }, "live-pattern");
            captureExport(writer => {
                verify(fit.running, "The structure export is requested while the scan is running");
                writer.saveStructure(inputs.live.structure);
            }, "live-structure");
        };
        fit.runningChanged.connect(exportWhileRunning);
        try {
            fit.start();
            tryVerify(() => witnessed, 10000, "Both export requests see the running scan");
            tryVerify(() => !fit.running, 20000, "The resumed scan reaches its terminal outcome");
        } finally {
            fit.runningChanged.disconnect(exportWhileRunning);
        }
    }

    function test_selected_single_fit_does_not_inherit_the_other_bank() {
        const input = inputs.selectedBank;
        open(input.source);
        const project = Session.project;
        startSingleDatasetFit(project, 0);
        verifySignedStatus();
        saveFitAs(input.source, input.saved);
        Session.closeProject();
        open(input.saved);
        const reopened = Session.project;
        compare(reopened.fit.outcome, "notPhysical", "The selected bank's fit failure survives Save");
        reopened.currentExperimentIndex = 0;
        tryVerify(() => reopened.readyForEdit(), 8000, "The rounded selected bank has settled");
        verify(signedWarnings().length === 0, "Rounding no longer exposes the fitted bank's inverted line");
        captureExport(writer => {
            if (writer.captureShown() !== "")
                writer.saveShown(input.bad);
        }, "selected-single-bad");
        reopened.currentExperimentIndex = 1;
        tryVerify(() => reopened.currentExperimentIndex === 1 && reopened.readyForEdit(), 8000,
                  "The separate physical bank's calculation is shown");
        captureExport(writer => {
            if (writer.captureShown() !== "")
                writer.saveShown(input.good);
        }, "selected-single-good");
    }

    function signedWarnings() {
        return Probe.rows(Session.loadWarnings).map(row => String(row.message)).filter(text =>
            /negative.{0,50}(?:surface roughness|factor)|surface roughness.{0,50}negative/i.test(text));
    }

    function checkRoundedWarning() {
        const previous = Session.project;
        open(inputs.rounded);
        tryVerify(() => Session.project !== previous && Session.project.readyForEdit(), 12000,
                  "The sound project has replaced the signed project and finished its calculation");
        compare(signedWarnings().length, 0, "The unrounded line has positive roughness");
        const fit = Session.project.fit;
        tryCompare(fit, "available", true, 10000, "The unrounded fit can run");
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 20000, "The unrounded fit has finished");
        compare(fit.outcome, "success", "The pre-rounding fit is physically accepted");
        compare(signedWarnings().length, 0, "The fit never reported this new negative reflection");
        saveFitAs(inputs.rounded, inputs.roundedSaved);
        tryVerify(() => signedWarnings().length === 1, 5000,
                  "Save publishes exactly one newly negative reflection");
        verify(/bank/.test(signedWarnings()[0]), "The rounded warning names the affected bank");
    }

    function test_save_reports_the_newly_negative_second_reflection() {
        Session.closeProject();
        open(inputs.newLine);
        const angles = inputs.newLineAngles;
        const namesAngle = (message, angle) => {
            const found = /2theta\s+([0-9.]+)\s+deg/.exec(message);
            return found !== null && Math.abs(Number(found[1]) - angle) < 0.01;
        };
        tryVerify(() => signedWarnings().some(message => namesAngle(message, angles.originalAngle)),
                  5000, "Before rounding the first line is already reported as negative");
        const before = signedWarnings();
        verify(!before.some(message => namesAngle(message, angles.angle)),
               "The second reflection is still positive before Save");
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(inputs.newLineSaved),
                               "Save As rounds the coefficient across the second reflection");
        const saved = SettingsProof.text(inputs.newLineSaved, "experiments/bank.edi");
        const coefficient = /^\s*_surface_roughness\.pitschke_a\s+([^\s]+)/m.exec(saved);
        // A free value is written with its uncertainty in brackets.
        verify(coefficient && Number(coefficient[1].split("(")[0]) === angles.rounded,
               "The second-line witness was saved above the independently placed Bragg sine");
        const repeated = signedWarnings().filter(message => namesAngle(message, angles.originalAngle));
        compare(repeated, before.filter(message => namesAngle(message, angles.originalAngle)),
               "Save does not repeat the already reported first reflection");
        tryVerify(() => signedWarnings().some(message => namesAngle(message, angles.angle) ||
                       /\((?:1\s+1\s+0|1\s+0\s+1|0\s+1\s+1)\)/.test(message)), 5000,
                  "Save reports the newly negative second reflection of the same kind");
    }

    function test_fit_and_reopen_warning() {
        open(inputs.source);
        compare(coefficientWarnings().length, 0,
                "The smooth specimen starts inside the physical coefficient range");
        const fit = Session.project.fit;
        tryCompare(fit, "available", true, 10000, "The ordinary measured fit is available");
        let started = false;
        const observe = () => {
            if (fit.running) {
                started = true;
                compare(coefficientWarnings().length, 0, "The app does not show a trial coefficient warning");
            }
        };
        fit.runningChanged.connect(observe);
        fit.start();
        tryVerify(() => started, 5000, "The real app fit worker starts");
        tryVerify(() => !fit.running && fit.outcome !== "", 20000, "The fit reaches its terminal outcome");
        fit.runningChanged.disconnect(observe);
        compare(fit.outcome, "success", "The smooth fit finishes with an accepted coefficient");
        tryVerify(() => coefficientWarnings().length === 1, 5000,
                  "Completion adds exactly one roughness range message before saving");
        const completed = coefficientWarnings()[0];
        verify(/bank/.test(completed), "The fit message identifies the experiment");
        verify(/pitschke_a\s*=\s*-\d/.test(completed), "The fit message gives the signed coefficient");
        verify(/\[0,\s*1\]/.test(completed), "The fit message gives the physical limits");

        saveFitAs(inputs.source, inputs.saved);
        Session.closeProject();
        open(inputs.saved);
        tryVerify(() => coefficientWarnings().length === 1, 5000,
                  "The reopened project reports the stored outside value exactly once");
        const reopened = coefficientWarnings()[0];
        verify(/loaded as saved/.test(reopened), "The reopen message identifies the saved value");
        verify(/pitschke_a\s*=\s*-\d/.test(reopened), "The reopen message gives the signed coefficient");
        verify(/\[0,\s*1\]/.test(reopened), "The reopen message repeats the physical limits");
        if (inputs.signed !== undefined)
            checkSignedFit();
        checkRoundedWarning();
        checkFailedOpenKeepsWarnings();
    }

    function exportSignedCalculationReport() {
        open(inputs.signedReport);
        const project = Session.project;
        tryCompare(project, "calculating", false, 15000,
                   "The no-fit signed calculation settles before the report captures the chart");
        AppState.open(AppState.Page.Report);
        let page, preview;
        tryVerify(() => {
            page = Render.descendants(window.contentItem).find(item => item.pageName === "report");
            preview = page && page.current && findChild(page, "report.preview");
            return !!preview;
        }, 5000, "The real Report page mounts its preview for the no-fit signed calculation");
        verify(waitForPolish(page) && waitForRendering(preview),
               "The finished report preview captures the live pattern figure");
        Ui.selectSidebarTab(test, page, "basic");
        Ui.expandGroup(test, Probe, window, "group.reportExport");
        const group = Ui.control(Probe, window, "group.reportExport");
        verify(group, "The report chart publishes through the production Export group");
        const save = Render.descendants(group).find(item => item.text === "Save report"
            && typeof item.clicked === "function" && item.enabled);
        verify(save, "Both selected report formats reach the enabled Save action");
        save.clicked();
        const htmlName = "reports/" + project.name + ".html";
        const pdfName = "reports/" + project.name + ".pdf";
        tryVerify(() => SettingsProof.fileFacts(inputs.signedReport, htmlName).bytes > 0
            && SettingsProof.fileFacts(inputs.signedReport, pdfName).bytes > 0,
            15000, "The production action writes both chart-bearing reports");
        return {htmlName, pdf: SettingsProof.pdfFacts(SettingsProof.childUrl(inputs.signedReport, pdfName))};
    }

    function powderChartPage(pdf) {
        verify(!pdf.error, "The saved PDF can be read");
        let inBank = false;
        const chartPages = [];
        for (const page of pdf.pages) {
            const heading = page.lines.find(line => /^\d+(?:\.\d+)+\.\s+bank$/.test(line.text));
            inBank = inBank || !!heading;
            if (!inBank)
                continue;
            for (const image of page.image_draws) {
                if (!heading || image.bounds[1] > heading.y)
                    chartPages.push(page);
            }
        }
        // The bank is the only experiment and comes after the structure.
        compare(chartPages.length, 1, "The PDF draws the powder chart in the bank section");
        return chartPages[0];
    }

    function test_signed_calculation_report_charts() {
        const {htmlName, pdf} = exportSignedCalculationReport();
        const html = SettingsProof.htmlModel(SettingsProof.childUrl(inputs.signedReport, htmlName));
        const bank = html.experiments.find(item => item.id === "bank");
        if (inputs.dataOnly) {
            const markup = SettingsProof.text(inputs.signedReport, htmlName);
            verify(bank && !/<div class="figure pattern-figure"/.test(markup),
                   "Selecting Data without Charts excludes the actual chart");
            const part = bank.categories.find(category => category.id === "data");
            verify(part && (part.table.row_count ?? part.table.rows.length) > 0
                   && part.table.columns.some(label => /calc/i.test(label)),
                   "The Data-only HTML publishes the named bank's calculated numbers");
            const qualified = /not physical|negative surface roughness/i;
            const dataMark = /"(?:(?:calculated_)?not_physical|negative_roughness)":true/;
            const dataModel = JSON.stringify(part);
            verify(qualified.test(dataModel) || dataMark.test(dataModel),
                   "The Data category carries its own physical qualification");
            verify(!pdf.error && pdf.pages.some(page => /\bcalc(?:ulated)?\b/i.test(page.text)
                   && qualified.test(page.text.replace(/\s+/g, " "))),
                   "The Data-only PDF qualifies its calculated numbers on the same page");
            return;
        }
        verify(bank && bank.pattern, "The saved HTML includes the actual named bank's chart");
        verify(bank.pattern.browser.annotations.some(note => note.xref === "paper" && note.yref === "paper"
                && /not.physical.*negative.surface.roughness/i.test(note.text)),
               "The HTML pattern object carries its own physical qualification without a fit");
        powderChartPage(pdf);
    }

    function test_signed_calculation_has_searchable_pdf_chart_caption() {
        const {pdf} = exportSignedCalculationReport();
        const chartPage = powderChartPage(pdf);
        verify(/not.physical|negative.surface.roughness/i.test(chartPage.text.replace(/\s+/g, " ")),
            "The PDF names the physical qualification on the chart's page");
    }

}
