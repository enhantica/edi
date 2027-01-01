// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/MeasuredLoad.js" as MeasuredLoad
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "NexusSeriesAxis"
    when: windowShown
    property var app
    property bool oldAsk
    readonly property var firstCounts: [9, 16, 25, 36]
    readonly property var lastCounts: [121, 144, 169, 196]

    Component {
        id: application
        Main { width: 1440; height: 900; visible: true }
    }

    function init() {
        oldAsk = Preferences.askDataLoadOptions;
        Preferences.askDataLoadOptions = true;
        app = application.createObject(null);
        verify(app !== null, "The series checks run in the production application window");
    }

    function cleanup() {
        Session.closeProject();
        app.close();
        app.destroy();
        Preferences.askDataLoadOptions = oldAsk;
    }

    function openMeasured(tof) {
        const template = tof ? ExampleRoots.fixed("pd-neut-tof_cecoal-polaris/project") :
                               "tests/fixtures/table_display";
        const location = SettingsProof.copyProject(Probe.repoUrl(template));
        verify(Session.openProject(location), "The private project opens with its own experiment calibration");
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project) &&
                  app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "The original experiment and window are ready before the series load");
        verify(counts().some(Number.isFinite), "The original experiment holds measured observations");
        return location;
    }

    function pattern() {
        return Probe.rows(Session.project.currentExperiment.pattern);
    }

    function axis() {
        return pattern().map(row => row.x);
    }

    function counts() {
        return pattern().map(row => row.intensityMeas);
    }

    function startSeries(data) {
        const source = Probe.repoUrl("tests/fixtures/online_links/" + data.source + ".h5");
        const project = Session.project;
        verify(!project.loadDatasets(project.currentExperiment, [source], true, data.copy),
               "A series waits for confirmation before replacing measured data (ADR-0149)");
        MeasuredLoad.answerOneWay(test, Ui.experimentDialog(test, app, "datasets.replaceData"), true);
        return project;
    }

    function confirmIfAsked(project, terminal) {
        const options = findChild(app, "dataLoad.options");
        tryVerify(() => (options !== null && options.opened) || terminal(), 10000,
                  "The series reaches Load measured data or settles directly: " + project.lastError);
        if (options !== null && options.opened) {
            const ok = options.standardButton(Dialog.Ok);
            tryVerify(() => ok.visible && ok.enabled, 4000, "The real options dialog allows the request to continue");
            mouseClick(ok, ok.width / 2, ok.height / 2);
        }
    }

    function checkAdvice(message) {
        const firstOnly = /first pattern only/i.exec(message);
        const copy = /\bcopy\b[^.\n;]*\bdata\b[^.\n;]*\b(?:into|in)\s+the\s+project\b/ig;
        const copyMentions = message.match(copy) ?? [];
        const copyPosition = message.search(copy);
        const explicit = /(?:add|supply|include)\b[^.\n;]*(?:wavelength|calibration)[^.\n;]*\b(?:to|in)\s+(?:the|this|your)\s+(?:NeXus\s+)?file\b/i;
        const withAntecedent = /\bno\s+(?:wavelength|d-to-TOF calibration)\b[^.\n;]*:\s*add it to the file\b/i;
        verify(explicit.test(message) || withAntecedent.test(message),
               "The refusal explains that adding the calibration to the file makes the series usable. " + message);
        verify(firstOnly !== null && copyMentions.length === 1 &&
               copyPosition > firstOnly.index &&
               !/[.!?\n;]/.test(message.slice(firstOnly.index, copyPosition)),
               "The copy advice is attached to First pattern only. " + message);
        const copySeries = /(?:^|[.!?;]\s*|\b(?:choose to|you can|you should)\s+)copy\s+(?:(?:the|this|all|whole|full|entire)\s+)*(?:series|patterns)\b/i;
        verify(!copySeries.test(message),
               "The refusal withholds a suggestion to copy the series. " + message);
    }

    function test_missing_calibration_refuses_series_data() {
        return [
            {tag: "linked-q", source: "series_uncalibrated_q", tof: false, copy: false},
            {tag: "copied-q", source: "series_uncalibrated_q", tof: false, copy: true},
            {tag: "linked-d", source: "series_uncalibrated_d", tof: true, copy: false},
            {tag: "copied-d", source: "series_uncalibrated_d", tof: true, copy: true}
        ];
    }

    function test_missing_calibration_refuses_series(data) {
        openMeasured(data.tof);
        const original = axis();
        const originalCounts = counts();
        const refusal = findChild(app, "refusal.dialog");
        const project = startSeries(data);
        confirmIfAsked(project, () => project.scan || (refusal !== null && refusal.opened));
        tryVerify(() => project.scan || (refusal !== null && refusal.opened), 10000,
                  "The requested series reaches its terminal outcome");
        verify(refusal !== null && refusal.opened, "The uncalibrated series is refused with a reason");
        checkAdvice(refusal.message);
        verify(!project.scan, "A refused series leaves the original experiment mode active");
        compare(axis(), original, "A refused series preserves the original observation positions");
        compare(counts(), originalCounts, "A refused series preserves the original measured counts");
    }

    function select(project, index, expectedCounts) {
        project.currentExperimentIndex = index;
        tryVerify(() => project.currentExperimentIndex === index && !project.calculating &&
                  Probe.datasetReady(project) && JSON.stringify(counts()) === JSON.stringify(expectedCounts),
                  10000, "Pattern " + index + " publishes its independently authored counts");
    }

    function test_supported_series_keeps_axis_data() {
        return [
            {tag: "linked-two-theta", source: "series_two_theta", copy: false, q: false},
            {tag: "copied-two-theta", source: "series_two_theta", copy: true, q: false},
            {tag: "linked-q-with-wavelength", source: "series_calibrated_q", copy: false, q: true},
            {tag: "copied-q-with-wavelength", source: "series_calibrated_q", copy: true, q: true}
        ];
    }

    function test_supported_series_keeps_axis(data) {
        const location = openMeasured(false);
        const project = startSeries(data);
        confirmIfAsked(project, () => project.scan);
        tryVerify(() => project.scan && project.experiments.count === 3, 10000,
                  "The supported NeXus file loads all three patterns together");
        select(project, 0, firstCounts);
        const first = axis();
        const expected = data.q ? [2, 3, 4, 5].map(q => 360 / Math.PI * Math.asin(q * 1.5406 / (4 * Math.PI))) :
                                  [20, 30, 40, 50];
        compare(first.length, expected.length, "The loaded pattern contains all authored x values");
        for (let i = 0; i < expected.length; ++i)
            verify(Math.abs(first[i] - expected[i]) < 1e-8, "The first load uses the source axis at observation " + i);
        const calibration = project.currentExperiment.instrument.parameterNamed("setup_wavelength");
        // The project writes calibrations without an s.u. at six significant digits.
        const changed = Number((calibration.value * 1.001).toPrecision(6));
        verify(changed !== calibration.value, "The six-digit wavelength edit differs from the original");
        calibration.value = changed;
        tryCompare(calibration, "value", changed, 2500, "The experiment wavelength changes before reading another pattern");
        select(project, 2, lastCounts);
        compare(axis(), first, "Selecting a different pattern reads different counts at the same x values");

        select(project, 0, firstCounts);
        verify(Session.save(), "The real project save persists the changed wavelength: " + Session.lastError);
        Session.closeProject();
        verify(Session.openProject(location), "The supported series project reopens after saving");
        const reopened = Session.project;
        tryVerify(() => reopened.scan && reopened.experiments.count === 3, 10000,
                  "Reopen retains all patterns of the supported series");
        select(reopened, 0, firstCounts);
        const stored = reopened.currentExperiment.instrument.parameterNamed("setup_wavelength").value;
        verify(stored === changed, "Reopen restores the exact six-digit wavelength that was saved");
        compare(axis(), first, "Reopening with the changed experiment wavelength preserves the original x values");
        select(reopened, 2, lastCounts);
        compare(axis(), first, "The other pattern preserves its x values after reopening as well");
    }

    function test_legacy_series_opens_without_observations_data() {
        return [{tag: "q"}, {tag: "d"}];
    }

    function test_legacy_series_opens_without_observations(data) {
        const model = "experiments/d20.edi";
        const location = JSON.parse(Probe.readReferenceFile("legacy-series.json"))[data.tag];
        const linkTags = text => text.split("\n").filter(line => /^_data_source\.(?:path|member|digest)\s/.test(line));
        const declared = linkTags(SettingsProof.text(location, model));
        compare(declared.length, 3, "The previous project has a path, signal member and digest for the real file");
        verify(Session.openProject(location), "The project with an affected link still opens: " + Session.lastError);
        tryVerify(() => !Session.project.calculating && Session.project.currentExperiment !== null, 10000,
                  "The legacy project retains its selected experiment");
        const reasons = Probe.rows(Session.loadWarnings).map(row => row.message);
        const reason = reasons.find(message => /(?:wavelength|calibration)/i.test(message) &&
                                               /first pattern only/i.test(message));
        verify(reason !== undefined, "The reopened project reports why its series cannot be used. " + reasons.join("\n"));
        checkAdvice(reason);
        verify(!counts().some(Number.isFinite), "The legacy series publishes no measured points at recalculated x values");
        verify(Session.save(), "The legacy project can be saved again: " + Session.lastError);
        const saved = linkTags(SettingsProof.text(location, model));
        const values = tags => tags.map(line => line.trim().replace(/\s+/, " ").replace(/['"]/g, "")).sort();
        compare(values(saved), values(declared), "Saving preserves the original series path, signal member and digest");
    }
}
