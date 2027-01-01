// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

ExperimentWorkflowSession {
    id: session
    property bool showInstrument: false
    property bool showRegions: false
    Component {
        id: loadWindow
        ApplicationWindow {
            visible: true
            readonly property Item activeGroup: surface
            Column {
                id: surface
                width: 650
                ExperimentsGroup {
                    width: parent.width
                    project: Session.project
                    pageShown: true
                }
                InstrumentGroup {
                    visible: session.showInstrument
                    experiment: visible && Session.project ? Session.project.currentExperiment : null
                }
            }
            ExcludedRegionsGroup {
                x: surface.width
                visible: session.showRegions
                experiment: visible && Session.project ? Session.project.currentExperiment : null
            }
            DataLoadOptionsDialog {}
            AppPreferencesDialog {}
        }
    }

    function initTestCase() {
        Session.closeProject();
        OnboardingProbe.startClock();
        app = loadWindow.createObject(null, {width: 1200, height: 900});
        verify(app !== null, "The load controls and dialogs render together in a real window");
        app.requestActivate();
        settle();
        tryCompare(app, "visible", true, 5000, "The load window opens before the first case");
        app.update();
        verify(waitForRendering(app.contentItem), "The load window renders before the first case");
    }

    function openPage() {
        settle();
        const group = pageControl("group.experiments");
        if (group.collapsed)
            click(group.titleArea);
        verify(!group.collapsed, "The production Experiments list is visible before choosing an input");
    }

    SignalSpy { id: settled; signalName: "dataLoadSettled" }

    function inputs() {
        const fixture = SettingsProof.fileObservation(mailbox, "inputs.json");
        verify(fixture.exists, "The measured load uses committed D20 observations");
        return JSON.parse(fixture.text);
    }

    function restoreD20(kind) {
        Session.closeProject();
        const path = kind ? inputs().prepared[kind] : inputs().project;
        verify(Session.openProject(path), "The D20 witness opens with its declared setup and known wavelength");
        openPage();
        settled.target = typeof Session.project.dataLoadSettled === "function" ? Session.project : null;
        settled.clear();
        return Session.project;
    }

    function controls(item, propertyName) {
        return Probe.objectsWithProperty(item, propertyName).concat(Render.descendants(item));
    }

    readonly property var steps: ["regions", "background", "scale"]

    function stepControl(panel, step) {
        const name = step === "regions" ? "excludedRegions" : step;
        return findChild(panel.contentItem, "dataLoad." + name);
    }

    function optionPanel() {
        const panel = findChild(app, "dataLoad.options");
        return panel && panel.visible ? panel : undefined;
    }

    function options(singleCrystal = false) {
        try {
            tryVerify(() => {
                settle();
                return optionPanel() !== undefined;
            }, 5000, "A measured-data route opens the production load-options dialog after reading its inputs");
        } catch (error) {
            const project = Session.project;
            const dialog = findChild(app, "dataLoad.options");
            console.warn("Load state: " + JSON.stringify({ask: project.askDataLoadOptions,
                question: project.dataLoadQuestion, refusal: project.lastError,
                settled: settled.signalArguments, reading: project.readingData,
                visible: dialog && dialog.visible, opened: dialog && dialog.opened}));
            throw error;
        }
        const panel = optionPanel();
        const names = ["Automatic excluded regions", "Automatic background", "Automatic scale"];
        for (let i = 0; i < steps.length; ++i) {
            const box = stepControl(panel, steps[i]);
            const shown = !singleCrystal || steps[i] === "scale";
            compare(Boolean(box && box.visible), shown,
                    "Powder offers all three steps and single crystal offers only scale (" + steps[i] + ")");
            if (!shown)
                continue;
            compare(box.text, names[i], "The automatic step uses its plain label on every load");
            verify(box.checked, "Measured loading checks the " + steps[i] + " option by default");
        }
        verify(!labels(panel).some(text => /^Loading\b.*\binto\b/i.test(text)),
               "The options omit the redundant Loading into heading");
        return panel;
    }

    function check_fresh_choices() {
        const project = restoreD20("fresh");
        verify(project.currentExperiment.calculationOnly && project.currentExperiment.scale === null,
               "The fresh witness has neither measured data nor a phase scale");
        loadD20(project);
        answer(options(), "Cancel");
    }

    function check_reload_choices_data() {
        const cases = [];
        for (const kind of steps)
            for (const selection of ["checked", "unchecked"])
                cases.push({tag: kind + "-" + selection, kind: kind, checked: selection === "checked"});
        return cases;
    }

    function valueOfStep(experiment, step) {
        const roles = parameters(experiment);
        if (step === "regions")
            return roles.excludedRegions;
        if (step === "background")
            return [roles.backgroundEstimateMode, roles.background];
        return roles.scale;
    }

    function check_reload_choices(data) {
        const project = restoreD20(data.kind);
        const before = snapshotOf(project);
        const held = valueOfStep(project.currentExperiment, data.kind);
        verify(project.currentExperiment.calculationOnly && before.measured.length === 0,
               "The earlier values belong to an unmeasured experiment");
        if (data.kind === "regions")
            compare(held.length, 2, "The prepared region witness has two independently authored intervals");
        else if (data.kind === "background")
            compare(held[1].length, 2, "The prepared background witness has two independently authored points");
        else
            compare(held.value, 0.03125, "The prepared scale witness has its explicitly entered scale");
        loadD20(project);
        const panel = options();
        compare(snapshotOf(project), before, "The open popup leaves the earlier data and values intact until OK");
        if (!data.checked)
            click(stepControl(panel, data.kind));
        answer(panel, "OK");
        waitForD20(project);
        const experiment = project.currentExperiment;
        const actual = valueOfStep(experiment, data.kind);
        if (!data.checked) {
            compare(actual, held, "An unchecked step preserves every earlier " + data.kind + " value");
        } else if (data.kind === "regions") {
            directBeamRegion(experiment);
        } else if (data.kind === "background") {
            compare(actual[0], held[0], "Estimating new points preserves the prior background mode");
            verify(actual[1].length >= 2 && JSON.stringify(actual[1]) !== JSON.stringify(held[1]),
                   "The checked background step computes a new envelope for the observations");
        } else {
            verify(Number.isFinite(actual.value) && actual.value > 0 && actual.value !== held.value,
                   "The checked scale step computes a new finite positive scale for the new data");
        }
        project.undo();
        compare(snapshotOf(project), before, "One Undo restores the data and the prepared values together");
    }

    function loadD20(project) {
        settled.clear();
        verify(project.loadDataInto(project.currentExperiment, inputs().measured),
               "The selected experiment accepts the D20 read request");
    }

    function waitForD20(project) {
        tryCompare(settled, "count", 1, 5000, "One D20 load reaches its settled boundary");
        verify(!project.currentExperiment.calculationOnly && measured(project.currentExperiment).length > 1000,
               "The load installs the full independently recorded D20 pattern");
    }

    function directBeamRegion(experiment) {
        const regions = Probe.rows(experiment.excludedRegions);
        compare(regions.length, 1, "The D20 pattern receives one ordinary excluded region");
        verifyBeamInterval(regions[0]);
        return regions[0];
    }

    function verifyBeamInterval(region) {
        verify(region.start <= 0.0953 && region.end >= 5.2953 && region.end <= 6.096,
               "The D20 interval covers the observed beam and its rising shoulder (observed " +
               region.start + " to " + region.end + ")");
    }

    function estimatedPoints(experiment) {
        return Probe.rows(experiment.background).map(row => [row.position, row.intensity.value]);
    }

    function loadForOrder(project, disabled) {
        loadD20(project);
        const panel = options();
        for (const step of disabled)
            click(stepControl(panel, step));
        answer(panel, "OK");
        waitForD20(project);
    }

    function check_record_automatic_order() {
        const project = restoreD20("order");
        compare(project.currentExperiment.backgroundEstimateUseModel, "subtract",
                "The order witness makes background estimation sensitive to the phase scale");
        loadForOrder(project, []);
        const combined = estimatedPoints(project.currentExperiment);
        const scale = project.currentExperiment.scale.value;
        const intervals = Probe.rows(project.currentExperiment.excludedRegions);
        compare(intervals.length, 1, "The order witness has one applied exclusion");
        const excluded = intervals[0];
        verify(combined.length >= 2 && combined.every(row => row[0] < excluded.start || row[0] > excluded.end),
               "Automatic background anchors lie outside the just-detected interval");
        verify(SettingsProof.write(mailbox, "automatic-order.json",
                                   JSON.stringify({combined, scale, start: excluded.start, end: excluded.end})),
               "The order controls share the same combined-transaction receipt");
    }

    function check_automatic_order_data() {
        return ["regions-first", "unmasked", "scale-first"].map(tag => ({tag}));
    }

    function check_automatic_order(data) {
        const receipt = SettingsProof.fileObservation(mailbox, "automatic-order.json");
        verify(receipt.exists, "The combined-transaction setup supplied its background and scale receipt");
        const reference = JSON.parse(receipt.text);
        const project = restoreD20("order");
        if (data.tag === "regions-first") {
            loadForOrder(project, ["background", "scale"]);
            tryCompare(project, "calculating", false, 5000,
                       "The masked calculation finishes before standalone Background Estimate");
            verify(project.estimateBackground(), "The standalone Background Estimate runs after the region-only load");
            compare(estimatedPoints(project.currentExperiment), reference.combined,
                    "The combined load estimates the background as if the regions were installed first");
            const initialScale = project.currentExperiment.scale.value;
            project.currentExperiment.linkedStructures.estimateScale();
            verify(project.currentExperiment.scale.value !== initialScale,
                   "The standalone Scale Estimate changes the held scale after the background");
            fuzzyCompare(project.currentExperiment.scale.value, reference.scale, 1e-9 * reference.scale,
                         "The combined scale matches the standalone estimate made after the background");
        } else if (data.tag === "unmasked") {
            loadForOrder(project, ["regions", "scale"]);
            const unmasked = estimatedPoints(project.currentExperiment);
            verify(unmasked.some(row => row[0] >= reference.start && row[0] <= reference.end),
                   "Without the region the estimator anchors on the excluded portion of the D20 pattern");
        } else {
            loadForOrder(project, ["background"]);
            tryCompare(project, "calculating", false, 5000,
                       "The scale-first calculation finishes before standalone Background Estimate");
            verify(project.estimateBackground(), "The reverse-order control estimates after scale has changed");
            const reversed = estimatedPoints(project.currentExperiment);
            verify(reversed.length !== reference.combined.length || reversed.some((row, i) =>
                       Math.abs(row[0] - reference.combined[i][0]) > 1e-8 ||
                       Math.abs(row[1] - reference.combined[i][1]) > 1e-6),
                   "Scale-before-background produces a different envelope for this measured pattern");
        }
    }

    function check_refused_options() {
        const project = restoreD20("all-uncalibrated");
        const before = snapshotOf(project);
        loadD20(project);
        const panel = options();
        compare(settled.count, 0, "Reading the data and showing the question does not settle the load");
        const wavelength = "instrument.setup_wavelength";
        verify(panel.essentials.some(field => field.item === wavelength),
               "The first load asks for the missing D20 wavelength before publishing observations");
        const invalid = project.dataLoadAnswer(wavelength, -1.87);
        verify(project.applyDataLoad([invalid], true, true, true),
               "The typed load boundary receives a negative wavelength even when called outside the form");
        compare(settled.count, 0, "Submitting choices returns before the terminal publication signal");
        tryCompare(settled, "count", 1, 5000, "A refused options transaction settles exactly once");
        compare(settled.signalArguments[0][1], false, "The settled outcome names the refused load");
        compare(snapshotOf(project), before, "A refused option preserves the unmeasured setup, values and Undo");
    }

    function check_preserved_auto_background() {
        const project = restoreD20("auto-background");
        const earlier = valueOfStep(project.currentExperiment, "background");
        compare(earlier[0], "auto", "The reload starts from an Auto background and its pre-existing estimate");
        verify(earlier[1].length > 0, "The retained-background control starts with a nonempty estimate");
        loadForOrder(project, ["background"]);
        tryCompare(project, "calculating", false, 5000, "The new pattern finishes its normal live calculation");
        compare(valueOfStep(project.currentExperiment, "background"), earlier,
                "Declining Auto background preserves its mode and points through calculation on the new data");
    }

    function check_empty_manual_background() {
        const project = restoreD20();
        const before = valueOfStep(project.currentExperiment, "background");
        const scale = project.currentExperiment.scale.value;
        compare(before, ["manual", []], "The scale witness starts from an empty manual background");
        loadForOrder(project, ["background"]);
        compare(valueOfStep(project.currentExperiment, "background"), before,
                "The checked scale step cannot seed any point into the declined manual background");
        verify(project.currentExperiment.scale.value !== scale, "The scale calculation actually runs in this load");
    }

    function check_copied_series_data() {
        return [{tag: "copy-cancel", copy: true}, {tag: "linked-cancel", copy: false},
                {tag: "copy-error", copy: true, missing: true},
                {tag: "copy-retired", copy: true, retired: true},
                {tag: "copy-refused", copy: true, refuse: true}];
    }

    function check_copied_series(data) {
        const root = data.refuse ? inputs().prepared["series-uncalibrated"] : inputs().project;
        const project = restoreD20(data.refuse ? "series-uncalibrated" : undefined);
        const before = snapshotOf(project);
        const copy = "scans/series/beam-1.xye";
        const source = "beam-1.xye";
        const receipts = [];
        const record = (attempt, loaded) => receipts.push({
            loaded: loaded,
            copied: SettingsProof.fileObservation(root, copy).exists,
            linked: SettingsProof.fileObservation(mailbox, source).exists
        });
        verify(!SettingsProof.fileObservation(root, copy).exists, "The project owns no staged series copy initially");
        let retired = false;
        project.dataLoadSettled.connect(record);
        try {
            const members = [...inputs().series];
            if (data.missing)
                members.push(Qt.resolvedUrl(mailbox + "/beam-3.xye"));
            verify(project.loadSeriesOfJointFits(project.currentExperiment, members, data.copy),
                   "The series route accepts the two measured groups");
            if (data.missing) {
                tryVerify(() => receipts.length === 1, 5000, "A missing copy source settles the series once");
                verify(/beam-3.*could not be copied/i.test(project.lastError),
                       "The worker reports a copy error after the earlier members could be copied");
                compare(receipts[0], {loaded: false, copied: false, linked: true},
                        "The failed copy is gone at settlement and the source survives");
                compare(snapshotOf(project), before, "A copy error leaves the original experiment and Undo intact");
                return;
            }
            const panel = options();
            verify(panel.question.hasRegions, "The staged series offers the exclusion detected in the D20 member");
            compare(snapshotOf(project), before, "A staged series owns no live edit while the question is open");
            compare(receipts.length, 0, "A series with an open question is still unsettled");
            compare(SettingsProof.fileObservation(root, copy).exists, data.copy,
                    "Only the copied series stages a member in the project");
            if (data.retired) {
                project.dataLoadSettled.disconnect(record);
                retired = true;
                Session.closeProject();
                verify(!SettingsProof.fileObservation(root, copy).exists,
                       "Retiring the project removes the staged copy before closing returns");
                verify(SettingsProof.fileObservation(mailbox, source).exists,
                       "Retiring the project preserves the linked source");
                return;
            }
            if (data.refuse) {
                const wavelength = "instrument.setup_wavelength";
                verify(panel.essentials.some(field => field.item === wavelength),
                       "The staged series asks for the missing wavelength");
                const invalid = project.dataLoadAnswer(wavelength, -1.87);
                verify(project.applyDataLoad([invalid], true, false, false),
                       "The staged series receives a typed answer that calibration must refuse");
            } else {
                answer(panel, "Cancel");
            }
            tryVerify(() => receipts.length === 1, 5000, "The series reports its terminal outcome once");
            compare(receipts[0].loaded, false, "The series settlement reports that nothing was loaded");
            verify(receipts[0].linked, "The original source still exists at failed settlement");
            verify(!receipts[0].copied, "The provisional copy is gone by the failed settlement callback");
            compare(snapshotOf(project), before, "The unsuccessful load preserves the original project and Undo");
        } finally {
            if (!retired)
                project.dataLoadSettled.disconnect(record);
        }
    }

    function check_copied_series_publication_data() {
        return ["missing-target", "nonlocal-scan"].map(tag => ({tag}));
    }

    function check_copied_series_publication(data) {
        const project = restoreD20("fresh");
        const root = inputs().prepared.fresh;
        const copy = "scans/series/beam-1.xye";
        let nestedRefusals = 0;
        const attemptOtherLoad = () => {
            if (nestedRefusals === 0) {
                nestedRefusals++;
                if (data.tag === "nonlocal-scan") {
                    verify(!project.loadDatasets(project.currentExperiment,
                                                 ["https://example.invalid/never-read.xye"], true, true),
                           "A reentrant scan load rejects a nonlocal file before reading");
                    verify(/not a local file/i.test(project.lastError),
                           "The second attempt reached the scan route's own refusal");
                } else {
                    verify(!project.loadDataInto(null, inputs().second),
                           "An independent load for a missing target is refused during the series edit");
                }
            }
        };
        let observing = false;
        try {
            verify(project.loadSeriesOfJointFits(project.currentExperiment, inputs().series, true),
                   "The copied series is scheduled for a real project");
            const dialog = options();
            for (const step of steps)
                click(stepControl(dialog, step));
            project.experimentModelsChanged.connect(attemptOtherLoad);
            observing = true;
            answer(dialog, "OK");
            tryCompare(settled, "count", 1, 5000, "The original copied series settles once");
            compare(settled.signalArguments[0][1], true, "The original series still publishes successfully");
            compare(nestedRefusals, 1, "The unrelated refused load was exercised during publication");
            const file = SettingsProof.fileObservation(root, copy);
            const source = SettingsProof.fileObservation(mailbox, "beam-1.xye");
            verify(file.exists && source.exists && file.text === source.text,
                   "The successful series keeps the copy through the unrelated synchronous refusal");
        } finally {
            if (observing)
                project.experimentModelsChanged.disconnect(attemptOtherLoad);
        }
    }

    function check_mixed_wavelength() {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The mixed batch starts from an explicitly created template");
        verify(project.setExperimentType(project.currentExperimentIndex, "sampleForm", "single crystal"),
               "Both files can load as single-crystal CW reflections");
        openPage();
        settled.target = Session.project;
        settled.clear();
        const header = Qt.resolvedUrl("../../fixtures/single_crystal/fullprof/sc-neut-cwl_tbti_basic/tbti.int");
        verify(project.loadDatasets(project.currentExperiment, [header, inputs().reflection], false, false),
               "The batch combines FullProf header calibration and a bare reflection list");
        const panel = options(true);
        compare(panel.essentials.length, 1, "The mixed batch asks once for the missing wavelength");
        compare(panel.essentials[0].item, "instrument.setup_wavelength",
                "The typed question identifies the missing calibration");
        const entry = findChild(panel.contentItem, "dataLoad.essential." + panel.essentials[0].item);
        verify(entry !== null, "The missing essential value is editable in the popup");
        compare(Number(entry.text), 1, "The new experiment starts with its prefilled placeholder value");
        entry.text = "1.43";
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The batch publishes its calibrated experiments together");
        const values = Probe.rows(project.experiments).map(row =>
            row.experiment.instrument.parameterNamed("setup_wavelength").value).sort();
        compare(values, [0.793, 1, 1.43], "The answer goes only to the bare file and keeps the independent FullProf header");
    }

    function check_region_suggestion_unchecked() {
        const project = restoreD20("regions");
        const previous = valueOfStep(project.currentExperiment, "regions");
        compare(previous.length, 2, "The D20 witness starts with two authored exclusions");
        loadD20(project);
        const panel = options();
        verify(panel.question.hasRegions, "The D20 read detects a region before confirmation");
        for (const edge of ["start", "end"]) {
            const field = findChild(panel.contentItem, "dataLoad.region.0." + edge);
            verify(!field || !field.visible, "A detected region has no editable " + edge + " input in the dialog");
        }
        const regions = stepControl(panel, "regions");
        tryVerify(() => {
            settle();
            return panel.opened && !isPolishScheduled(panel.contentItem) && Ui.exposed(regions.indicator);
        }, 2000, "The open options dialog lays out the actual excluded-regions checkbox indicator");
        app.update();
        verify(waitForRendering(app.contentItem), "The checkbox position comes from the rendered popup");
        click(regions.indicator);
        compare(steps.map(step => stepControl(panel, step).checked), [false, true, true],
                "Pointer input declines only automatic excluded regions before confirmation");
        answer(panel, "OK");
        waitForD20(project);
        compare(valueOfStep(project.currentExperiment, "regions"), previous,
                "Confirmation with regions off preserves the previous intervals");
    }

    function check_sidebar_estimate() {
        const project = restoreD20("regions");
        loadForOrder(project, ["regions", "background", "scale"]);
        const experiment = project.currentExperiment;
        const before = valueOfStep(experiment, "regions");
        compare(before.length, 2, "The earlier hand-entered exclusions are still present");
        showRegions = true;
        try {
            const estimate = findChild(app.contentItem, "excludedRegions.estimate");
            verify(estimate && estimate.visible && estimate.enabled,
                   "The measured powder experiment offers an enabled sidebar Estimate button");
            compare(estimate.text, "Estimate", "The detected regions action has the sidebar Estimate label");
            click(estimate);
            const note = findChild(app.contentItem, "excludedRegions.estimateNote");
            tryVerify(() => Probe.rows(experiment.excludedRegions).length === 3 || (note && note.text !== ""),
                      2000, "The sidebar click either adds a region or reports a detector refusal");
            const rows = Probe.rows(experiment.excludedRegions);
            compare(rows.length, 3, "Estimate adds the D20 exclusion and preserves both earlier regions; note: " + (note ? note.text : ""));
            const beam = rows.find(row => row.start <= 0.0953);
            verify(beam !== undefined, "The sidebar Estimate adds the low-angle exclusion");
            verifyBeamInterval(beam);
            project.undo();
            compare(valueOfStep(project.currentExperiment, "regions"), before,
                    "One Undo removes exactly the Estimate edit");
            verify(!project.currentExperiment.calculationOnly, "Undo preserves the measured D20 pattern");
        } finally {
            showRegions = false;
        }
    }

    function loadWish(replace = false) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The measured WISH witness uses a new powder experiment");
        verify(project.setExperimentType(project.currentExperimentIndex, "beamMode", "time-of-flight"),
               "The experiment is declared as time-of-flight powder before loading WISH");
        if (replace)
            project.currentExperiment.excludedRegions.append();
        openPage();
        settled.target = project;
        settled.clear();
        verify(project.loadDataInto(project.currentExperiment, inputs().wish),
               "The load route accepts the raw WISH bank as a TOF pattern");
        return project;
    }

    function check_tof_region_note() {
        loadWish();
        const panel = options();
        const note = findChild(panel.contentItem, "dataLoad.excludedRegions.note");
        verify(note && /noisy ends.*time-of-flight/i.test(note.text) && /sidebar.*Excluded regions/i.test(note.text),
               "The TOF explanation identifies noisy ends and the sidebar control");
        verify(panel.question.hasRegions, "The initial WISH question reports that noisy ends were detected");
        answer(panel, "Cancel");
    }

    function verifyWishRegions(regions) {
        compare(regions.length, 2, "The first WISH bank has two separate unreliable ends");
        const [start, tail] = [...regions].sort((a, b) => a.start - b.start);
        // Median adjacent jumps in blocks of 20, divided by median counts, settle near 6100 µs
        // and rise again across the irregular tail from roughly 235000 to 244000 µs.
        verify(start.start <= 4862.5732 && start.end >= 5550 && start.end <= 6455,
               "The WISH short-TOF mask covers the initial unstable block and preserves the settled signal");
        verify(tail.start >= 234500 && tail.start <= 244500 && tail.end >= 256691.6094,
               "The WISH long-TOF mask covers the high-scatter tail through the final measured sample");
    }

    SignalSpy { id: loadInformation; signalName: "information" }
    SignalSpy { id: loadSummary; signalName: "message" }

    function check_unmeasured_regions_data() {
        return Object.keys(inputs().unmeasured).map(tag => ({tag}));
    }

    function check_unmeasured_regions(data) {
        const fixture = inputs().unmeasured[data.tag];
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "A new powder experiment receives the measured file");
        if (fixture.beamMode === "time-of-flight")
            verify(project.setExperimentType(project.currentExperimentIndex, "beamMode", fixture.beamMode),
                   "TOF observations use a time-of-flight experiment");
        if (data.replace) {
            project.currentExperiment.excludedRegions.append();
            compare(Probe.rows(project.currentExperiment.excludedRegions).length, 1,
                    "An authored region exists before the replacement load");
        }
        openPage();
        settled.target = project;
        settled.clear();
        loadInformation.target = project;
        loadInformation.clear();
        loadSummary.target = project;
        loadSummary.clear();
        verify(project.loadDataInto(project.currentExperiment, fixture.path),
               "The normal data-load route schedules the constructed powder pattern");
        const panel = options();
        compare(panel.question.hasRegions, fixture.intervals.length > 0 || Boolean(fixture.legacyReason),
                "The options report exclusions only for patterns with detected unmeasured or unreliable points");
        compare(panel.question.hasUnmeasured, fixture.intervals.length > 0,
                "The dialog reports when there are unmeasured points");
        compare(panel.question.onlyUnmeasured, fixture.intervals.length > 0 && !fixture.legacyReason,
                "The dialog distinguishes unmeasured points from proposals for measured points");
        for (const field of panel.essentials) {
            const value = field.item.endsWith("setup_wavelength") ? "1.54" :
                field.item.endsWith("calib_d_to_tof_linear") ? "4000" : "0";
            panel.checkEssential(field.item, value);
        }
        click(stepControl(panel, "background"));
        click(stepControl(panel, "scale"));
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The load settles after accepting the dialog");
        compare(settled.signalArguments[0][1], true, "The observations and exclusions are accepted");
        const experiment = project.currentExperiment;
        const messages = loadInformation.signalArguments.map(args => String(args[0]));
        if (fixture.observations) {
            compare(measured(experiment), fixture.observations,
                    "The plain Bragg reader keeps every authored row and its explicit uncertainty");
            const skipped = loadSummary.signalArguments.map(args => String(args[0]))
                .filter(message => /1 row.*intensity.*0 skipped/i.test(message));
            compare(skipped.length, 0, "The load never reports the measured zero as skipped");
            if (fixture.measuredZero?.length) {
                const signed = messages.filter(message => /\b(?:at or below|nonpositive|zero or negative)\b|≤\s*0/i.test(message));
                compare(signed.length, 1, "Messages reports the retained signed measurements once");
                const kept = /\b(\d+) of (\d+) points is at or below zero with an uncertainty of its own: they count in the fit\b/.exec(signed[0]);
                verify(kept !== null, "Messages explains that the signed measurement counts in the fit");
                compare([Number(kept[1]), Number(kept[2])], [fixture.measuredZero.length, fixture.observations.length],
                        "Messages names the exact authored measured-zero and total counts");
            }
        }
        const intervals = Probe.rows(experiment.excludedRegions).sort((a, b) => a.start - b.start);
        if (!fixture.legacyReason)
            compare(intervals.length, 0,
                    "Unmeasured points do not create stored regions or retain a replaced region");
        tryVerify(() => !experiment.pattern.stale && !project.calculating, 5000,
                  "The loaded pattern publishes its calculated inclusion status");
        const pattern = Probe.rows(experiment.pattern);
        if (fixture.measuredZero) {
            const zero = pattern.filter(row => fixture.measuredZero.includes(row.x));
            compare(zero.map(row => row.x), fixture.measuredZero,
                    "Each authored measured zero appears in the calculated pattern");
            verify(zero.every(row => !row.unmeasured && row.calcStatus === "incl"),
                   "The calculated pattern includes the measured zero in the fit");
        }
        const inInterval = (x, bounds) => x >= bounds[0] && x <= bounds[1];
        const expectedUnmeasured = pattern.filter(row =>
            fixture.intervals.some(bounds => inInterval(row.x, bounds))).map(row => row.x);
        compare(pattern.filter(row => row.unmeasured).map(row => row.x), expectedUnmeasured,
                "Every actual pattern row is marked unmeasured exactly where the file declares it");
        for (const [first, last] of fixture.intervals) {
            verify(expectedUnmeasured.includes(first) && expectedUnmeasured.includes(last),
                   "The boundary observations of each authored unmeasured interval are present in the pattern");
        }
        const expectedExcluded = pattern.filter(row =>
            fixture.intervals.some(bounds => inInterval(row.x, bounds)) ||
            intervals.some(region => row.x >= region.start && row.x <= region.end)).map(row => row.x);
        compare(pattern.filter(row => row.calcStatus === "excl").map(row => row.x), expectedExcluded,
                "The calculation excludes exactly the authored unmeasured rows and the separately stored regions");
        const listed = fixture.count
            ? [[fixture.intervals[0][0], fixture.intervals[fixture.intervals.length - 1][1]]] : fixture.intervals;
        const notMeasured = messages.filter(message => /\bnot measured\b/i.test(message));
        // Reading the file tells how many points have counts and no uncertainty (ADR-0126), apart from the places.
        const fileMessages = notMeasured.filter(message => /\buncertainty of zero\b/i.test(message));
        const deadMessages = notMeasured.filter(message => !fileMessages.includes(message));
        compare(fileMessages.length, fixture.countedWithoutUncertainty > 0 ? 1 : 0,
                "One message tells of the points with counts and an uncertainty of zero: " + JSON.stringify(notMeasured));
        if (fileMessages.length > 0)
            compare(Number(fileMessages[0].match(/(\d+) of \d+ points/)?.[1]), fixture.countedWithoutUncertainty,
                    "The message on the uncertainties gives the number of these points: " + fileMessages[0]);
        compare(deadMessages.length, listed.length,
                "Messages names each unmeasured place up to five, or groups the remaining cases into one line");
        const decimals = fixture.beamMode === "time-of-flight" ? 2 : 3;
        for (const [index, [first, last]] of listed.entries()) {
            const message = deadMessages[index];
            const plain = message.replace(/\u2212/g, "-").replace(/,(?=\d{3}\b)/g, "");
            const bounds = plain.match(/ from ([+-]?\d+(?:\.\d+)?) to ([+-]?\d+(?:\.\d+)?) were not measured:/i);
            const point = plain.match(/ at ([+-]?\d+(?:\.\d+)?) was not measured:/i);
            const expected = (first === last ? [first] : [first, last]).map(value => Number(value.toFixed(decimals)));
            compare((bounds ?? point)?.slice(1).map(Number), expected,
                    "The not-measured message names the complete signed operands: " + message);
            const grouped = plain.match(/^(\d+) points in (\d+) places of /i);
            compare(grouped ? grouped.slice(1).map(Number) : null,
                    fixture.count ? [fixture.count.points, fixture.count.places] : null,
                    "Only a grouped note has an exact count of the unmeasured points and places: " + message);
            compare((plain.match(/\b\d+ points in \d+ places\b/gi) ?? []).length, fixture.count ? 1 : 0,
                    "Individual notes carry no grouped count and grouped notes give it once: " + message);
        }
        const removed = messages.map(message =>
            message.match(/^The (\d+) excluded region(?:s|\(s\))? of .+ removed:/i))
            .filter(Boolean).map(match => Number(match[1]));
        compare(removed, data.replace ? [1] : [],
                "Messages separately identifies the exact number of removed stored regions");
        for (const message of deadMessages)
            verify(!/\b(?:added|replaced)\b/i.test(message),
                   "A derived not-measured interval is reported without an authored region edit");
        if (fixture.legacyReason) {
            const legacy = intervals;
            if (fixture.beamMode === "time-of-flight")
                verifyWishRegions(legacy);
            else {
                compare(legacy.length, 1, "The mixed CW pattern still has one direct-beam region");
                verifyBeamInterval(legacy[0]);
            }
            compare(messages.filter(message => message.toLowerCase().includes(fixture.legacyReason)).length,
                    legacy.length, "Each beam or noisy-end proposal keeps its own reason in Messages");
        }
    }

    function check_unmeasured_replacement_message() {
        check_unmeasured_regions({tag: "cwl-singleton", replace: true});
    }

    function check_unmeasured_with_regions_off_data() {
        return ["neutron", "tof"].map(tag => ({tag}));
    }

    function check_unmeasured_with_regions_off(data) {
        const fixture = inputs().unchecked[data.tag];
        const load = file => {
            Session.closeProject();
            verify(Session.openProject(fixture.project), "The witness opens with its powder profile and phase");
            openPage();
            const project = Session.project;
            settled.target = project;
            settled.clear();
            verify(project.loadDataInto(project.currentExperiment, file),
                   "The powder load accepts the authored observations");
            const panel = options();
            const regions = stepControl(panel, "regions");
            verify(regions && regions.checked, "The dialog starts with optional regions checked");
            click(regions);
            verify(!regions.checked, "The optional regions step is switched off before confirmation");
            answer(panel, "OK");
            tryCompare(settled, "count", 1, 5000, "The load settles with regions unchecked");
            compare(settled.signalArguments[0][1], true, "The unchecked region step permits the load");
            return project;
        };
        const clean = load(fixture.clean).currentExperiment;
        const background = estimatedPoints(clean);
        const scale = clean.scale.value;
        verify(background.length >= 2 && background.every(row => row.every(value => Number.isFinite(value))) &&
               Number.isFinite(scale) && scale > 0 && scale !== 0.4,
               "The omitted-channel control estimates both background and scale: " +
               background.length + " points, scale " + scale);
        const project = load(fixture.padded);
        const experiment = project.currentExperiment;
        compare(estimatedPoints(experiment), background,
                "The background estimate is identical to one with the unmeasured channel removed");
        fuzzyCompare(experiment.scale.value, scale, Math.abs(scale) * 1e-8,
                     "The scale estimate is identical to one with the unmeasured channel removed");

        tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
                  "The loaded pattern is ready for its constant-background fit");
        experiment.scale.value = 0;
        experiment.scale.free = false;
        experiment.backgroundEstimateMode = "manual";
        experiment.backgroundType = "polynomial";
        const terms = experiment.backgroundTerms;
        if (terms.count === 0)
            terms.append();
        const coefficient = Probe.rows(terms).find(term => term.order === 0)?.coef;
        verify(terms.count === 1 && coefficient !== undefined,
               "The weighted-mean witness fits only a constant background");
        coefficient.value = 1;
        coefficient.free = true;
        tryVerify(() => !project.calculating && project.fit.available, 8000,
                  "The real fit is available after loading with regions unchecked");
        fitFinished.target = project.fit;
        fitFinished.clear();
        project.fit.start();
        tryVerify(() => fitFinished.count === 1 || project.fit.outcome === "failed", 15000,
                  "The fit reaches a terminal result");
        compare(project.fit.outcome, "success", "The unmeasured channel cannot make the fit refuse");
        const fitted = Probe.rows(project.currentExperiment.backgroundTerms).find(term => term.order === 0);
        fuzzyCompare(fitted.coef.value, fixture.mean, 1e-4,
                     "The fit obtains the weighted mean of only the measured observations");
    }

    SignalSpy { id: fitFinished; signalName: "finished" }

    function check_tof_load_message_data() {
        return ["added", "replaced"].map(tag => ({tag}));
    }

    function check_tof_load_message(data) {
        const project = loadWish(data.tag === "replaced");
        const dialog = options();
        loadInformation.target = project;
        loadInformation.clear();
        click(stepControl(dialog, "background"));
        click(stepControl(dialog, "scale"));
        answer(dialog, "OK");
        tryCompare(settled, "count", 1, 5000, "One TOF load settles with its proposed exclusions");
        compare(settled.signalArguments[0][1], true, "The TOF pattern and exclusions are accepted");
        verifyWishRegions(Probe.rows(project.currentExperiment.excludedRegions));
        const messages = loadInformation.signalArguments.map(args => String(args[0]))
            .filter(message => /excluded region/i.test(message));
        compare(messages.length, 2, "The load describes both excluded intervals");
        verify(messages.every(message => /noisy end/i.test(message) && message.includes(data.tag)),
               "The notes identify the noisy ends and whether the exclusions are added or replaced");
    }

    function check_tof_estimate_undo() {
        const project = loadWish();
        const panel = options();
        for (const step of steps)
            click(stepControl(panel, step));
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The WISH file settles with detection disabled");
        compare(settled.signalArguments[0][1], true, "The calibrated WISH data is loaded");
        const experiment = project.currentExperiment;
        const earlier = snapshotOf(project);
        compare(Probe.rows(experiment.excludedRegions).length, 0,
                "The experiment has no earlier regions to account for");
        showRegions = true;
        try {
            const estimate = findChild(app.contentItem, "excludedRegions.estimate");
            verify(estimate && estimate.visible && estimate.enabled,
                   "The measured WISH experiment offers sidebar Estimate");
            click(estimate);
            tryCompare(experiment.excludedRegions, "count", 2, 2000,
                       "One Estimate action adds both independently bounded ends");
            verifyWishRegions(Probe.rows(experiment.excludedRegions));
            click(estimate);
            compare(experiment.excludedRegions.count, 2, "A repeated Estimate adds no duplicate regions");
            project.undo();
            compare(snapshotOf(project), earlier,
                    "One Undo removes both new exclusions and preserves the earlier measured experiment");
        } finally {
            showRegions = false;
        }
    }

    function answer(panel, label) {
        const button = panel.standardButton(label === "OK" ? Dialog.Ok : Dialog.Cancel);
        verify(button !== null && button.visible, "The measured-data options expose the " + label + " action");
        click(button);
        tryVerify(() => optionPanel() === undefined, 3000, "The response closes the measured-data options");
    }

    function snapshotOf(project) {
        const experiment = project.currentExperiment;
        return {count: project.experiments.count, index: project.currentExperimentIndex,
                input: experiment.text.inputText,
                measured: experiment.calculationOnly ? [] : measured(experiment),
                roles: parameters(experiment), undo: project.canUndo};
    }

    function dataAction(project, name) {
        const row = project.currentExperimentGroup;
        const firstLoad = !project.scan && project.currentExperiment.calculationOnly;
        const rowAction = firstLoad ? "experiments.loadData." : "experiments.datasets.";
        click(pageControl(rowAction + row));
        let menu;
        tryVerify(() => {
            settle();
            menu = Probe.objectsNamed(app, "experiments.load.dataMenu").find(item => item.opened);
            return menu !== undefined;
        }, 3000, "The selected experiment opens its measured-data menu");
        const action = Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .find(item => item.objectName === "experiments.load." + name);
        verify(action !== undefined, "The measured-data menu exposes the requested route");
        return action;
    }

    function openMeasured(project, route) {
        const file = inputs().measured;
        if (route === "web") {
            click(dataAction(project, "dataWeb"));
            onlineDialog = findChild(pageItem(), "onlineLoad");
            verify(onlineDialog !== null, "The measured-data route opens the actual web loader");
            tryCompare(onlineDialog, "opened", true, 3000, "The collection loader is ready before search");
            const search = onlineDialog.search;
            search.setField("id", "lbco-hrpt-xye");
            search.search();
            tryCompare(search, "busy", false, 3000, "The offline fixture search has finished");
            result("lbco-hrpt-xye", "Data");
            loadResult(0);
        } else if (route === "batch") {
            verify(project.loadDatasets(project.currentExperiment, [file, inputs().second], false, false),
                   "The batch load reads two distinct files as separate experiments");
        } else {
            const chooser = Probe.objectsWithProperty(app, "selectedFile").find(
                item => /load measured data/i.test(item.title));
            verify(chooser !== undefined && !chooser.visible,
                   "The measured-data chooser is available before its route is opened");
            chooser.currentFolder = inputs().directory;
            chooser.selectedFile = file;
            // The local-files source replaces the Text columns menu action.
            click(dataAction(project, "dataFiles"));
            tryCompare(chooser, "visible", true, 3000, "The real menu opens the prepared chooser");
            compare(String(chooser.selectedFile), file, "The chooser carries the requested input file");
            chooser.accept();
            tryCompare(chooser, "visible", false, 3000, "The file selection closes before options");
        }
    }

    function check_cancel_options_data() {
        return ["file", "web", "batch", "prepared"].map(tag => ({tag: tag}));
    }

    function check_cancel_options(data) {
        const prepared = data.tag === "prepared";
        const project = restoreD20(prepared ? "all" : undefined);
        const original = snapshotOf(project);
        if (prepared) {
            verify(project.currentExperiment.calculationOnly && original.measured.length === 0,
                   "The prepared setup has no observations before its first load");
            project.currentExperiment.name = "earlier-scan";
            verify(project.canUndo, "A real edit exists in the history before Cancel");
        }
        const before = snapshotOf(project);
        openMeasured(project, data.tag);
        const panel = options();
        compare(snapshotOf(project), before, "The pending options do not publish measured data or another edit");
        if (data.tag === "web")
            verify(!labels(panel).some(text => /^(?:radiation(?: probe)?|probe)\b/i.test(text)),
                   "The collection's explicit neutron metadata does not prompt for radiation");
        answer(panel, "Cancel");
        compare(snapshotOf(project), before, "Cancel retains the selected experiment, measurements and Undo history");
        if (prepared) {
            project.undo();
            compare(snapshotOf(project), original, "The first Undo still reaches the earlier edit after cancelling the first load");
        }
    }

    function check_apply_batch() {
        const project = restoreD20();
        const simulation = project.currentExperiment;
        verify(simulation.calculationOnly, "The starting D20 setup is a simulation, even with its full angle grid");
        const before = snapshotOf(project);
        openMeasured(project, "batch");
        const panel = options();
        compare(project.experiments.count, before.count, "The pending batch publishes no experiment");
        verify(panel.question.hasRegions, "The typed question reports a detected region for the batch");
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The two inputs settle as one batch");
        compare(project.experiments.count, before.count + 2,
                "One confirmation adds both separate experiments and keeps the selected setup");
        const loaded = Probe.rows(project.experiments).map(row => row.experiment);
        verify(loaded.includes(simulation) && simulation.calculationOnly,
               "The original calculation-only setup stays separate from the two measured members");
        const patterns = loaded.filter(experiment => !experiment.calculationOnly).map(experiment =>
            ({experiment, observed: measured(experiment)}));
        compare(patterns.length, 2, "Exactly two members carry measured observations after confirmation");
        const beam = patterns.find(({observed}) => observed.length > 1000 &&
            observed[0][0] === 0.0953 && observed[0][1] === 4085.802 && observed[0][2] === 27.899);
        const ordinary = patterns.find(({observed}) => observed.length === 3 &&
            observed[0][0] === 18 && observed[0][1] === 51 && observed[0][2] === 3);
        verify(beam && ordinary, "Each measured member matches its own first input observation");
        compare(ordinary.observed, [[18, 51, 3], [19, 61, 4], [20, 89, 6]],
                "The ordinary member contains its complete three-row input");
        directBeamRegion(beam.experiment);
        compare(Probe.rows(ordinary.experiment.excludedRegions).length, 0, "The ordinary member gets no beam region");
        verify(optionPanel() === undefined, "The second file does not prompt again");
        project.undo();
        compare(snapshotOf(project), before, "One Undo restores the whole pre-batch project selection");
    }

    function check_apply_options_data() {
        return ["defaults", "scale", "background", "excluded regions"].map(tag => ({tag: tag}));
    }

    function check_apply_options(data) {
        const project = restoreD20();
        const before = snapshotOf(project);
        const priorScale = project.currentExperiment.scale.value;
        compare(priorScale, 0.03125, "The D20 setup carries a distinctive fixed phase scale");
        loadD20(project);
        const panel = options();
        if (data.tag !== "defaults")
            click(stepControl(panel, data.tag === "excluded regions" ? "regions" : data.tag));
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "One load settles after the combined options transaction");
        const experiment = project.currentExperiment;
        const observed = measured(experiment);
        verify(observed.length > 1000, "OK installs the observed D20 pattern even with an option unchecked");
        compare(observed[0], [0.0953, 4085.802, 27.899], "The first observation retains its raw angle, count and uncertainty");
        const regions = Probe.rows(experiment.excludedRegions);
        if (data.tag === "excluded regions")
            compare(regions.length, 0, "Unchecking exclusion keeps the original empty interval table");
        else {
            directBeamRegion(experiment);
        }
        if (data.tag === "background") {
            compare(parameters(experiment).background, before.roles.background,
                    "Unchecking background preserves the entire point table");
            compare(experiment.backgroundEstimateMode, before.roles.backgroundEstimateMode,
                    "Unchecking background preserves the prior estimate mode");
        } else {
            compare(experiment.backgroundEstimateMode, before.roles.backgroundEstimateMode,
                    "The automatic load estimate preserves the experiment's background mode");
            verify(Probe.rows(experiment.background).length >= 2, "Automatic background places a fitted envelope");
        }
        if (data.tag === "scale")
            compare(experiment.scale.value, priorScale, "Unchecking scale preserves the entered phase scale");
        else
            verify(Number.isFinite(experiment.scale.value) && experiment.scale.value > 0 && experiment.scale.value !== priorScale,
                   "The peak-height control applies a finite non-identity factor to the linked phase");
        project.undo();
        const restored = snapshotOf(project);
        compare(restored.input, before.input, "One Undo restores the previous persisted experiment inputs");
        compare(restored.roles, before.roles, "One Undo restores scales, background and excluded regions");
        compare(restored.measured, before.measured, "One Undo restores the prior measured pattern");
        compare(restored.undo, before.undo, "One Undo returns to the preceding history boundary");
    }

    function check_wavelength_data() {
        return ["missing", "experiment", "file"].map(tag => ({tag: tag}));
    }

    function check_wavelength(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The measured data has an explicitly created target");
        if (data.tag === "file")
            verify(project.setExperimentType(project.currentExperimentIndex, "sampleForm", "single crystal"),
                   "A FullProf reflection file loads into a single-crystal target");
        openPage();
        if (data.tag === "experiment") {
            showInstrument = true;
            const field = pageControl("instrument.setup_wavelength");
            verify(field !== null && field.enabled,
                   "The instrument page exposes the wavelength value box");
            app.requestActivate();
            click(field);
            field.forceActiveFocus();
            tryVerify(() => {
                settle();
                return field.activeFocus;
            }, 2000, "The wavelength box receives the typed input");
            verify(SettingsProof.type(field, "1.0") && SettingsProof.key(field, Qt.Key_Return),
                   "Entering one Å explicitly submits the same numerical value as the placeholder");
        }
        const file = data.tag === "file" ? Qt.resolvedUrl(
            "../../fixtures/single_crystal/fullprof/sc-neut-cwl_tbti_basic/tbti.int") : inputs().second;
        verify(project.loadDataInto(project.currentExperiment, file), "The measured file reaches the options review");
        const panel = options(data.tag === "file");
        const asksWavelength = labels(panel).some(text => /^Wavelength(?:\s*[:(Å]|$)/i.test(text));
        compare(asksWavelength, data.tag === "missing",
                "The options ask for wavelength only when the file and existing setup cannot supply it");
        answer(panel, "Cancel");
    }

    function check_wavelength_refusal() {
        Session.closeProject();
        const fixture = inputs().refusal;
        verify(Session.openProject(fixture.project), "The single-crystal project opens with its known unit cell");
        const project = Session.project;
        openPage();
        verify(project.loadDataInto(project.currentExperiment, fixture.reflection),
               "The bare reflection file asks for its missing wavelength");
        const panel = options(true);
        const field = panel.essentials.find(entry => entry.item.includes("setup_wavelength"));
        verify(field !== undefined, "The single-crystal project needs its wavelength confirmed");
        // For the roughly 10 Å cubic cell, Bragg's law gives 2d < 2 Å for (9 7 7).
        panel.checkEssential(field.item, "10");
        verify(/10 Å is too long.*reflection \(9 7 7\) cannot be reached/i.test(panel.essentialsRefusal),
               "The refusal says which reflection is unreachable at the entered wavelength");
        verify(!panel.standardButton(Dialog.Ok).enabled, "The refused wavelength cannot be accepted");
        panel.checkEssential(field.item, "0.793");
        verify(panel.standardButton(Dialog.Ok).enabled, "The feasible wavelength clears the refusal");
        answer(panel, "Cancel");
    }

    function check_xray_doublet_pair() {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The X-ray witness starts with an empty experiment");
        verify(project.setExperimentType(project.currentExperimentIndex, "radiationProbe", "xray"),
               "The load uses the X-ray powder calibration");
        openPage();
        settled.target = project;
        settled.clear();
        const prior = snapshotOf(project);
        verify(project.loadDataInto(project.currentExperiment, inputs().second),
               "The bare X-ray counts reach the setup dialog");
        const panel = options();
        panel.checkEssential("instrument.setup_wavelength", "1.5406");
        panel.checkEssential("instrument.setup_wavelength_2", "");
        panel.checkEssential("instrument.setup_wavelength_2_to_1_ratio", "0");
        verify(panel.standardButton(Dialog.Ok).enabled, "A zero ratio is valid for a single wavelength");
        panel.checkEssential("instrument.setup_wavelength_2_to_1_ratio", "0.5");
        verify(!panel.standardButton(Dialog.Ok).enabled && /second wavelength/i.test(panel.essentialsRefusal),
               "The dialog identifies the absent second wavelength and disables OK");
        const answers = [project.dataLoadAnswer("instrument.setup_wavelength", 1.5406),
                         project.dataLoadAnswer("instrument.setup_wavelength_2_to_1_ratio", 0.5)];
        verify(project.applyDataLoad(answers, false, false, false),
               "The load transaction receives the same invalid pair when called directly");
        tryCompare(settled, "count", 1, 5000, "The attempted doublet load reports its outcome");
        compare(settled.signalArguments[0][1], false,
                "The popup refuses a positive ratio with an absent second wavelength");
        compare(snapshotOf(project), prior, "The refused pair writes neither measured data nor calibration or Undo");
    }

    function check_xray_complete_draft_data() {
        return ["ratio-first", "wavelength-first"].map(tag => ({tag}));
    }

    function check_xray_complete_draft(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The draft witness starts with an empty experiment");
        verify(project.setExperimentType(project.currentExperimentIndex, "radiationProbe", "xray"),
               "The draft witness uses X-ray powder calibration");
        openPage();
        settled.target = project;
        settled.clear();
        verify(project.loadDataInto(project.currentExperiment, inputs().second),
               "The bare X-ray pattern reaches the draft dialog");
        const dialog = options();
        const wavelength = "instrument.setup_wavelength_2";
        const ratio = "instrument.setup_wavelength_2_to_1_ratio";
        const ok = dialog.standardButton(Dialog.Ok);
        dialog.checkEssential("instrument.setup_wavelength", "1.5406");
        dialog.checkEssential(wavelength, "");
        if (data.tag === "ratio-first") {
            dialog.checkEssential(ratio, "0.5");
            verify(!ok.enabled, "A ratio alone cannot complete the draft");
            dialog.checkEssential(wavelength, "1.5444");
        } else {
            dialog.checkEssential(wavelength, "1.5444");
            dialog.checkEssential(ratio, "0.5");
        }
        verify(ok.enabled, "Either edit order produces the same admissible doublet");
        dialog.checkEssential(wavelength, "");
        verify(!ok.enabled, "Clearing the second wavelength invalidates the existing positive ratio");
        dialog.checkEssential(wavelength, "1.5444");
        verify(ok.enabled, "Restoring the second wavelength revalidates the full draft");
        for (const step of steps)
            click(stepControl(dialog, step));
        answer(dialog, "OK");
        tryCompare(settled, "count", 1, 5000, "One complete draft settles");
        compare(settled.signalArguments[0][1], true, "The complete doublet is accepted");
        const instrument = project.currentExperiment.instrument;
        compare(instrument.parameterNamed("setup_wavelength_2").value, 1.5444,
                "The prepared project publishes the chosen second wavelength");
        compare(instrument.parameterNamed("setup_wavelength_2_to_1_ratio").value, 0.5,
                "The prepared project publishes the chosen positive ratio");
        const second = instrument.parameterNamed("setup_wavelength_2");
        second.value = 0;
        compare(second.value, 1.5444, "The Main tab parameter writer refuses to clear an active second line");
        const weight = instrument.parameterNamed("setup_wavelength_2_to_1_ratio");
        weight.value = 0;
        second.value = 0;
        compare(second.value, 0, "The Main tab can clear the second line after disabling its ratio");
    }

    function check_shared_xray_wavelength() {
        Session.closeProject();
        verify(Session.openProject(inputs().shared_xray), "The two-bank X-ray fixture opens");
        const project = Session.project;
        tryCompare(project, "calculating", false, 5000, "The fixture finishes its initial calculation");
        const rows = Probe.rows(project.experiments);
        compare(rows.length, 2, "Two measured banks share the same calibration field");
        const primary = rows.find(row => row.experiment.name === "lab").experiment.instrument;
        const follower = rows.find(row => row.experiment.name === "second").experiment.instrument;
        const first = primary.parameterNamed("setup_wavelength_2");
        const edited = follower.parameterNamed("setup_wavelength_2");
        verify(first.shared && edited.shared, "Both parameters participate in the write");
        compare(primary.parameterNamed("setup_wavelength_2_to_1_ratio").value, 0.5,
                "The first bank requires the second wavelength");
        compare(follower.parameterNamed("setup_wavelength_2_to_1_ratio").value, 0,
                "The addressed bank would admit a zero second wavelength on its own");
        edited.value = 0;
        verify(/second wavelength/i.test(edited.lastError), "The Main tab reports the other bank's pair refusal");
        compare([first.value, edited.value], [1.5444, 1.5444], "Refusal leaves both members untouched");
        edited.value = 1.542;
        compare([first.value, edited.value], [1.542, 1.542], "An admissible edit is published for both members");
    }

    function labels(panel) {
        return controls(panel.contentItem, "text")
            .filter(item => typeof item.text === "string" && item.visible)
            .map(item => item.text.trim());
    }

    function check_essential_fields_data() {
        return [
            {tag: "powder-cwl", ids: ["setup_wavelength"]},
            {tag: "powder-xray", probe: "xray",
             ids: ["setup_wavelength", "setup_wavelength_2", "setup_wavelength_2_to_1_ratio"]},
            {tag: "powder-tof", tof: true,
             ids: ["calib_d_to_tof_offset", "calib_d_to_tof_linear", "calib_d_to_tof_quadratic"]},
            {tag: "crystal-cwl", crystal: true, ids: ["setup_wavelength"]},
            {tag: "crystal-tof", crystal: true, tof: true, ids: []}
        ];
    }

    function check_essential_fields(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The registry case starts from the common explicit Create action");
        const index = project.currentExperimentIndex;
        if (data.crystal)
            verify(project.setExperimentType(index, "sampleForm", "single crystal"),
                   "The registry admits the requested single-crystal form");
        if (data.tof)
            verify(project.setExperimentType(index, "beamMode", "time-of-flight"),
                   "The registry admits the requested time-of-flight mode");
        if (data.probe)
            verify(project.setExperimentType(index, "radiationProbe", data.probe),
                   "The registry admits the requested radiation probe");
        const rows = data.tof ? "1 1 0 41 2 0.85\n2 1 0 73 4 1.15\n3 2 0 290 9 1.4\n"
                              : "1 1 0 41 2\n2 1 0 73 4\n3 2 0 290 9\n";
        verify(SettingsProof.write(mailbox, "reflections.hkl", rows),
               "The reflection fixture carries its own non-default values");
        const file = data.crystal ? Qt.resolvedUrl(mailbox + "/reflections.hkl") : inputs().second;
        openPage();
        verify(project.loadDataInto(project.currentExperiment, file),
               "The registered type accepts its own measured file format");
        const panel = options(Boolean(data.crystal));
        const values = panel.essentials.map(entry => findChild(panel.contentItem, "dataLoad.essential." + entry.item));
        compare(panel.essentials.map(entry => entry.item.split(".").pop()).sort(), [...data.ids].sort(),
                "The registered type asks for exactly its missing wavelength or calibration fields");
        verify(values.every(field => field && field.visible), "Each essential value has a visible input");
        if (values.length > 1) {
            // The row places its fields when it is next laid out, not as they are made.
            tryVerify(() => values[values.length - 1].x > values[0].x, 5000, "The essential fields are laid out");
            for (let i = 1; i < values.length; ++i) {
                compare(values[i].parent, values[0].parent, "Essential fields share one row");
                compare(values[i].y, values[0].y, "Essential fields are single-row aligned");
                fuzzyCompare(values[i].width, values[0].width, 0.01, "Essential fields have equal widths");
                verify(values[i].x > values[i - 1].x, "Adjacent essential fields are side by side");
            }
        }
        if (data.crystal)
            verify(!panel.question.hasRegions, "Single-crystal data gets no region proposals through the caller");
        const fields = labels(panel);
        if (data.tof && data.crystal)
            verify(!fields.some(text => /^wavelength\b|\bDIFC\b/i.test(text)),
                   "Single-crystal TOF uses the file's per-reflection wavelengths without powder calibration");
        answer(panel, "Cancel");
    }

    function check_skip_options_data() {
        return ["file", "web", "batch", "prepared"].map(tag => ({tag: tag}));
    }

    function check_skip_options(data) {
        const prepared = data.tag === "prepared";
        const project = restoreD20(prepared ? "all" : "fresh");
        const before = snapshotOf(project);
        try {
            if (data.tag === "file")
                disableQuestionsInPreferences();
            else
                Preferences.askDataLoadOptions = false;
            tryCompare(project, "askDataLoadOptions", false, 3000,
                       "The production setting disables optional questions on the project");
            if (prepared)
                loadD20(project);
            else
                openMeasured(project, data.tag);
            if (data.tag !== "batch") {
                const panel = options();
                compare(panel.essentials.length, 0, "A calibrated file needs no essential value with the switch off");
                const copy = findChild(panel.contentItem, "dataLoad.copy");
                verify(copy && copy.visible && copy.checked,
                       "The single-file storage choice remains visible and defaults to copying the small input");
                compare(settled.count, 0, "The single-file load awaits the storage confirmation");
                answer(panel, "OK");
            }
            tryCompare(settled, "count", 1, 5000, "The calibrated load applies the defaults exactly once");
            compare(settled.signalArguments[0][1], true, "The default load settles successfully");
            compare(optionPanel(), undefined, "The default load finishes without a further prompt");
            if (prepared) {
                waitForD20(project);
                const loaded = project.currentExperiment;
                directBeamRegion(loaded);
                compare(loaded.backgroundEstimateMode, before.roles.backgroundEstimateMode,
                        "The default initial load preserves the prior background mode");
                const background = parameters(loaded).background;
                verify(background.length >= 2 && JSON.stringify(background) !== JSON.stringify(before.roles.background),
                       "The default initial load computes a new background envelope");
                verify(Number.isFinite(loaded.scale.value) && loaded.scale.value > 0 &&
                       loaded.scale.value !== before.roles.scale.value,
                       "The default initial load recomputes the earlier scale");
                project.undo();
                compare(snapshotOf(project), before, "One Undo restores the unmeasured setup and values");
                return;
            }
            if (data.tag === "batch") {
                compare(project.experiments.count, before.count + 2,
                        "The silent batch adds both requested separate experiments");
                const loaded = Probe.rows(project.experiments).map(row => row.experiment);
                verify(loaded.some(experiment => !experiment.calculationOnly &&
                       measured(experiment).length > 1000 && experiment.backgroundEstimateMode === "manual" &&
                       Probe.rows(experiment.background).length >= 2),
                       "The silent batch estimates the D20 background once and leaves it in Manual");
                return;
            }
            const experiment = project.currentExperiment;
            verify(!experiment.calculationOnly, "A single-file load with the defaults installs the measurements");
            compare(experiment.backgroundEstimateMode, "manual",
                    "The default single-file load keeps the new experiment in Manual");
            verify(Probe.rows(experiment.background).length >= 2,
                   "The default single-file load still estimates a background envelope");
            if (data.tag !== "file")
                return;
            compare(Probe.rows(experiment.excludedRegions).length, 1,
                    "The default single-file load applies the D20 low-angle exclusion");
            resetProject(false);
            const missing = Session.project;
            verify(missing.createExperiment(), "The missing-value control has a fresh experiment");
            verify(missing.loadDataInto(missing.currentExperiment, inputs().second),
                   "An uncalibrated CW load reaches the value check with the switch off");
            const required = options();
            verify(labels(required).some(text => /^Wavelength\b/i.test(text)),
                   "Turning off the optional popup still asks for missing wavelength");
            answer(required, "Cancel");
        } finally {
            const panel = optionPanel();
            if (panel)
                panel.reject();
            Preferences.askDataLoadOptions = true;
            Preferences.dialogShown = false;
        }
    }

    function disableQuestionsInPreferences() {
        Preferences.dialogTab = "projects";
        Preferences.dialogShown = true;
        const preferences = findChild(app, "preferences");
        tryVerify(() => {
            settle();
            return preferences.opened;
        }, 3000, "The production Preferences dialog opens on Projects");
        const choice = findChild(preferences, "preferences.askDataLoadOptions");
        verify(choice !== null, "The Projects tab exposes its measured-data loading preference");
        compare(choice.currentText, "Ask about the options", "The preference starts on the prompt option");
        const index = choice.find("Apply the defaults");
        verify(index >= 0, "The production preference contains the labelled default choice");
        app.requestActivate();
        click(choice);
        const list = choice.popup.contentItem;
        let option;
        tryVerify(() => {
            settle();
            option = list.itemAtIndex(index);
            return choice.popup.opened && option && Ui.exposed(option);
        }, 3000, "The preference renders the requested choice in its popup");
        app.update();
        verify(waitForRendering(option), "The requested preference option renders before the click");
        click(option);
        tryVerify(() => {
            settle();
            return choice.currentIndex === index && !choice.popup.visible;
        }, 3000, "Selecting the visible preference applies its labelled choice");
        click(preferences.standardButton(Dialog.Ok));
        tryCompare(preferences, "opened", false, 3000,
                   "Preferences closes before loading the known-wavelength dataset");
    }

    function cleanup() {
        showInstrument = false;
        Preferences.askDataLoadOptions = true;
        Preferences.dialogShown = false;
        const panel = optionPanel();
        if (panel)
            panel.reject();
        const page = pageItem();
        const menu = page && findChild(page, "experiments.load.dataMenu");
        if (menu && menu.visible)
            menu.close();
        for (const chooser of Probe.objectsWithProperty(app, "selectedFile"))
            if (chooser.visible && /measured data/i.test(chooser.title))
                chooser.reject();
        settled.target = null;
        Session.closeProject();
        cleanupOnlineControls();
    }
}
