// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "MeasuredLoad.js" as MeasuredLoad

TestCase {
    id: test
    name: "PowderCalculation"
    when: windowShown
    property var app

    Component {
        id: application
        Main {}
    }
    FontMetrics { id: selectorInk }
    SignalSpy { id: fitRefusal; signalName: "refused" }

    function initTestCase() {
        RunLog.dismissCrash();
    }

    function init() {
        AppState.reset();
        app = application.createObject(null, {
            width: 1400,
            height: 1000,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "The Calculation tests use the rendered production application");
    }

    function cleanup() {
        Session.closeProject();
        Probe.releaseScratchProjects();
        if (app) {
            app.close();
            app.destroy();
            app = null;
        }
    }

    function page(name) {
        Ui.click(test, Probe, app, "appBar.tab." + name);
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        return Ui.page(app);
    }

    function openProject(path, methods = {}) {
        const copy = SettingsProof.copyProject(Probe.repoUrl(path));
        for (const phase of Object.keys(methods)) {
            const file = "structures/" + phase + ".edi";
            const structure = SettingsProof.text(copy, file);
            verify(structure.includes("data_" + phase), "The authored method is set on the intended structure block");
            const tag = phase === "beta" ? "_edi_structure.calc_method" : "_structure.calc_method";
            verify(SettingsProof.write(copy, file, structure + "\n" + tag + " " + methods[phase] + "\n"), "The disposable input declares each requested method through its structure item");
        }
        if (Object.values(methods).includes("pawley"))
            seedPawleyRows(copy);
        verify(Session.openProject(copy), "The real app opens the hand-authored powder project: " + Session.lastError);
        tryVerify(() => app.pagesWanted > 0 && app.pagesWanted === app.pagesBuilt, 10000, "The app instantiates the production workflow pages");
        tryCompare(Session.project, "calculating", false, 10000, "The loaded powder fixture finishes calculating before pointer input");
        return copy;
    }

    function widthWitness(u, asScan = false, fitWidth = false, sampleDensity = 1) {
        const folder = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        const structure = "structures/phase.edi";
        const cell = SettingsProof.text(folder, structure);
        verify(SettingsProof.write(folder, structure, cell.replace(
            /(_cell\.length_[abc] )4\.1/g, (_, tag) => tag + "1")),
               "The disposable cubic structure has one-angstrom edges");
        const filename = "experiments/bank.edi";
        const original = SettingsProof.text(folder, filename);
        const start = original.indexOf("\nloop_\n_preferred_orientation.structure_id");
        verify(start > 0 && original.includes("_peak.broad_gauss_u 0") && original.includes("phase 0.7"),
               "The authored bank has an independent scale and width");
        const firstShell = 2 * Math.asin(1.54 / 2) * 180 / Math.PI;
        const measurements = [];
        // The extra points resolve the width at the first shell. With W fixed, a
        // pure Gaussian authored at U=-0.07 has a valid shell and an invalid tail.
        const theta = firstShell * Math.PI / 360;
        const shellWidthSquared = 0.15 - 0.07 * Math.tan(theta) ** 2;
        const subdivisions = fitWidth ? Math.max(20, sampleDensity) : sampleDensity;
        for (let index = 0; index <= 16 * subdivisions; ++index) {
            const angle = 97 + index / subdivisions;
            const exponent = (angle - firstShell) ** 2 *
                (fitWidth ? 4 * Math.LN2 / shellWidthSquared : 2);
            const noise = fitWidth ? ((index % 7) - 3) * 0.031 : 0;
            const counts = 1 + 150 * Math.exp(-exponent) + noise;
            measurements.push(angle + " " + counts.toFixed(7) + " 1");
        }
        const experiment = original.slice(0, start)
            .replace("_peak.broad_gauss_u 0", "_peak.broad_gauss_u " + u + (fitWidth ? "()" : ""))
            .replace("phase 0.7", "phase 0.7()") +
            "\n_background.type polynomial\n_background.origin 100\nloop_\n_background.id\n_background.order\n_background.coef\nc0 0 " +
            (fitWidth ? "1" : "0") + "\n" +
            "\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n" +
            measurements.join("\n") + "\n";
        verify(SettingsProof.write(folder, filename, experiment), "The observed range includes the first shell and its tail");
        const cleanMeasurements = measurements.filter(row => Number(row.split(" ")[0]) <= 107).join("\n") + "\n";
        verify(SettingsProof.write(folder, "clean.xye", cleanMeasurements),
               "The replacement witness omits the nonphysical measured tail and keeps the Bragg peak");
        if (asScan) {
            verify(SettingsProof.write(folder, "scan/1-tail.xye", measurements.join("\n") + "\n") &&
                   SettingsProof.write(folder, "scan/2-clean.xye", cleanMeasurements),
                   "Two scan points have the same fixed U and W but different measured ranges");
            verify(SettingsProof.write(folder, "analysis/analysis.edi",
                '_edi.schema_version 3\n_fitting_mode.type sequential\n' +
                '_sequential_fit.data_dir scan\n_sequential_fit.file_pattern "*.xye"\n'),
                   "The two inputs belong to one ordinary sequential scan");
        }
        verify(Session.openProject(folder), "The normal reader opens the width witness: " + Session.lastError);
        return widthControls(folder);
    }

    function widthControls(folder, names = ["broad_gauss_u", "broad_gauss_w"]) {
        const project = Session.project;
        tryCompare(project, "calculating", false, 10000, "The width witness settles before Fit");
        const experimentPage = page("experiment");
        const group = Ui.find(experimentPage, "group.peak_profile", true);
        verify(group, "The real Experiment page exposes its peak profile group");
        group.collapsed = false;
        const field = name => {
            const id = "instrument_profile." + name;
            let control;
            tryVerify(() => (control = Ui.control(Probe, app, id)) && Ui.rendered(control),
                      5000, "The instrument profile renders " + name);
            return control;
        };
        return {folder, project, u: field(names[0]), w: field(names[1])};
    }

    function waitForWidthFit(project) {
        Session.loadWarnings.dismissAll();
        project.fit.start();
        tryVerify(() => !project.fit.running && project.fit.outcome !== "", 15000,
                  "The ordinary Fit reaches a terminal result or refusal");
    }

    function gaussianMessages() {
        return Probe.rows(Session.loadWarnings).filter(entry =>
            /After the fit,.*Gaussian.*fitted range/i.test(entry.message) &&
            /bank/i.test(entry.message) && /phase/i.test(entry.message));
    }

    function checkGaussianFinding(witness) {
        tryVerify(() => witness.u.item.domainWarning.includes("Gaussian") &&
                  String(witness.u.color) === String(Style.Colors.red), 5000,
                  "The fit's Gaussian finding paints the responsible U red");
        verify(!witness.w.item.domainWarning.includes("Gaussian") && String(witness.w.color) !== String(Style.Colors.red),
               "The same fit leaves the contributing positive W unmarked");
        tryVerify(() => gaussianMessages().length === 1, 2000,
                  "The shown fit explains the Gaussian width once with its bank and phase");
    }

    function checkCleanWidth(witness, transition) {
        tryVerify(() => !witness.u.item.domainWarning.includes("Gaussian") &&
                  String(witness.u.color) !== String(Style.Colors.red) &&
                  String(witness.w.color) !== String(Style.Colors.red) &&
                  gaussianMessages().length === 0, 5000,
                  "No stale Gaussian mark or Messages line remains " + transition);
    }

    function chooseWidthScanPoint(project, index) {
        project.currentExperimentIndex = index;
        tryVerify(() => project.currentExperimentIndex === index && Probe.datasetReady(project) &&
                  project.readyForEdit(), 8000, "The selected scan point has its real data and fit record");
    }

    function test_plain_fit_reports_a_nonphysical_total_width() {
        // For d=1 Å and wavelength 1.54 Å the only accessible shell is near 100.7°.
        // U=-0.07 and W=0.15 give a positive variance there and a negative one at 113°.
        const badTail = widthWitness(-0.07);
        checkCleanWidth(badTail, "before any fit");
        const project = badTail.project;
        waitForWidthFit(project);
        verify(["success", "maxIterations", "noStep"].includes(project.fit.outcome),
               "Fit finishes with a valid width at the only Bragg shell and an invalid measured tail");
        compare(badTail.u.item.value, -0.07, "The width diagnosis reads the finished fit's fixed U");
        checkGaussianFinding(badTail);

        tryVerify(() => project.canUndo && project.readyForEdit(), 5000, "The held fit has an Undo step");
        project.undo();
        checkCleanWidth(widthControls(badTail.folder), "after Undo removes the held fit");
        tryVerify(() => project.canRedo && project.readyForEdit(), 5000, "The undone fit can be restored");
        project.redo();
        checkGaussianFinding(widthControls(badTail.folder));

        tryVerify(() => project.readyForEdit(), 8000, "The restored fit settles before Save");
        verify(Session.save(), "Save writes the actual adopted fit");
        tryVerify(() => (SettingsProof.fileObservation(badTail.folder, "analysis/analysis.edi").text ?? "")
                  .includes("_fit_result.result_kind"), 10000, "The fit record reaches disk before reopening");
        Session.closeProject();
        verify(Session.openProject(badTail.folder), "Reopening reads the same saved fit and measured range");
        const reopened = widthControls(badTail.folder);
        checkGaussianFinding(reopened);
        const experiment = reopened.project.currentExperiment;
        MeasuredLoad.run(test, app, reopened.project, () => {
            reopened.project.askReplacing(experiment, () => {
                verify(reopened.project.loadDataInto(experiment, SettingsProof.childUrl(badTail.folder, "clean.xye")),
                       "The ordinary data loader replaces the fitted bank's measured range");
            });
            Ui.experimentDialog(test, app, "datasets.replaceData").accept();
        });
        checkCleanWidth(widthControls(badTail.folder), "after measured replacement leaves the old held fit");
        Session.closeProject();
        verify(Session.openProject(badTail.folder), "The saved marked project can be shown again before switching projects");
        checkGaussianFinding(widthControls(badTail.folder));
        const goodTail = widthWitness(-0.01);
        checkCleanWidth(goodTail, "after loading another project");
        waitForWidthFit(goodTail.project);
        verify(["success", "maxIterations", "noStep"].includes(goodTail.project.fit.outcome),
               "The positive-width control finishes a fit");
        checkCleanWidth(goodTail, "after a negative U gives a positive total width");
        Session.closeProject();

        const scan = widthWitness(-0.07, true);
        const series = scan.project;
        checkCleanWidth(scan, "before fitting the two-point scan");
        series.fit.start();
        tryVerify(() => !series.fit.running && series.fit.scanFitted === 2, 20000,
                  "The ordinary scan fit keeps both independently measured points");
        chooseWidthScanPoint(series, 0);
        checkGaussianFinding(widthControls(scan.folder));
        chooseWidthScanPoint(series, 1);
        let point = widthControls(scan.folder);
        compare(point.u.item.value, -0.07, "The clean point has the same path and fixed U as the marked point");
        checkCleanWidth(point, "while showing the fitted point with the shorter measured range");
        chooseWidthScanPoint(series, 0);
        checkGaussianFinding(widthControls(scan.folder));

        series.analysis.fittingMode = "single";
        tryVerify(() => series.readyForEdit(), 8000, "The shown scan point can start a plain refit");
        waitForWidthFit(series);
        verify(["success", "maxIterations", "noStep"].includes(series.fit.outcome),
               "The plain refit of the shown scan point finishes");
        checkGaussianFinding(widthControls(scan.folder));
        chooseWidthScanPoint(series, 1);
        checkCleanWidth(widthControls(scan.folder), "after leaving the refitted scan point");
        chooseWidthScanPoint(series, 0);
        checkGaussianFinding(widthControls(scan.folder));
    }

    function widthOnDisk(folder) {
        const observed = SettingsProof.fileObservation(folder, "experiments/bank.edi");
        const match = observed.text?.match(/^_(?:peak|instrument_profile)\.broad_gauss_u\s+([^\s(]+)/m);
        return match ? Number(match[1]) : NaN;
    }

    function shellAndTail(u, w, transition) {
        const shellTanSquared = (1.54 / 2) ** 2 / (1 - (1.54 / 2) ** 2);
        verify(w + u * shellTanSquared > 0 && w + u * Math.tan(113 * Math.PI / 360) ** 2 < 0,
               "The one P1 shell stays physical and the measured tail stays nonphysical " + transition);
    }

    function fitRecord(folder) {
        const file = SettingsProof.text(folder, "analysis/analysis.edi");
        return file.split(/\n(?:\s*\n)+/).filter(block => /^_fit_(?:result|parameter)[._]/m.test(block)).join("\n");
    }

    function test_adopting_save_keeps_a_width_verdict_with_an_equal_fit_record() {
        const before = widthWitness(-0.065, false, true);
        waitForWidthFit(before.project);
        verify(["success", "maxIterations", "noStep"].includes(before.project.fit.outcome),
               "The trial adopts the real width result before establishing the saved record");
        checkGaussianFinding(before);
        tryVerify(() => findChild(app, "appBar.button.save")?.enabled, 15000,
                  "The app-bar Save becomes enabled when the fit is published");
        Ui.click(test, Probe, app, "appBar.button.save");
        tryVerify(() => fitRecord(before.folder).includes("_fit_result.result_kind"),
                  15000, "The ordinary Save establishes a canonical held-fit record");
        const initialRecord = fitRecord(before.folder);
        const path = "experiments/bank.edi";
        const text = SettingsProof.text(before.folder, path);
        const token = /(^_(?:peak|instrument_profile)\.broad_gauss_u\s+)(-\d+\.\d+)\((\d+)\)/m;
        const fitted = text.match(token);
        verify(fitted !== null, "The fitted U is stored as a decimal IUCr pair");
        // Add one tenth of the last place and express the same uncertainty at
        // that new place. The approved writer rounds back to the original token.
        const extra = fitted[2] + "1(" + fitted[3] + "0)";
        Session.closeProject();
        verify(SettingsProof.write(before.folder, path, text.replace(token, () => fitted[1] + extra)),
               "Only the experiment U spelling changes in the copied, already held fit");
        verify(Session.openProject(before.folder), "The unchanged fit record opens with the extra-digit U");
        const shown = widthControls(before.folder);
        verify(shown.u.item.value !== Number(fitted[2]), "The loaded U has a genuinely different numerical value");
        shellAndTail(shown.u.item.value, shown.w.item.value, "before the equal-record Save");
        checkGaussianFinding(shown);
        Session.save();
        tryVerify(() => widthOnDisk(before.folder) === Number(fitted[2]) &&
                  shown.u.item.value === Number(fitted[2]), 15000, "Save writes and adopts the rounded U");
        shellAndTail(shown.u.item.value, shown.w.item.value, "after the equal-record Save");
        compare(fitRecord(before.folder), initialRecord, "The saved fit record and start rows are equal across the rounded U Save");
        checkGaussianFinding(widthControls(before.folder));
        Session.closeProject();
        verify(Session.openProject(before.folder), "The same fit record and rounded width reopen");
        checkGaussianFinding(widthControls(before.folder));
    }

    function zeroLorentzWitness(fittedZero, scan, fittedGaussian = !fittedZero, pawley = false) {
        const folder = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        const phase = SettingsProof.text(folder, "structures/phase.edi")
            .replace(/(_cell\.length_[abc] )4\.1/g, (_, key) => key + "2");
        verify(SettingsProof.write(folder, "structures/phase.edi",
                                   phase + (pawley ? "\n_structure.calc_method pawley\n" : "")),
               "The cubic two-angstrom witness gives one shell in the authored TOF range");
        const path = "experiments/bank.edi";
        const model = "data_bank\n_edi.schema_version 3\n_calculator.type crysta\n_experiment_type.sample_form powder\n" +
            "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n" +
            "_experiment_type.beam_mode \"time-of-flight\"\n_peak_profile.function tof_pseudo_voigt\n" +
            "_peak_profile.cutoff_widths 8\n_instrument_profile.broad_gauss_sigma_0 " +
            (fittedGaussian ? "25()" : "25") + "\n_instrument_profile.broad_gauss_sigma_1 0\n" +
            "_instrument_profile.broad_gauss_sigma_2 0\n_instrument_profile.broad_lorentz_gamma_0 " +
            (fittedZero ? "0()" : "0") + "\n_instrument.calib_d_to_tof_offset 0\n" +
            "_instrument.calib_d_to_tof_linear 1000\n_instrument.calib_d_to_tof_quadratic 0\n" +
            "_instrument.setup_twotheta_bank 90\n_background.type polynomial\n_background.origin 2000\n" +
            "loop_\n_background.id\n_background.order\n_background.coef\nc0 0 0\n" +
            "loop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 1\n" +
            (pawley ? "loop_\n_extracted_intensity.structure_id\n_extracted_intensity.index_h\n" +
                      "_extracted_intensity.index_k\n_extracted_intensity.index_l\n" +
                      "_extracted_intensity.f_squared\nphase 1 0 0 1\n" : "") +
            "loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n";
        const grid = Array.from({length: 21}, (_, row) => 1990 + row);
        verify(SettingsProof.write(folder, path, model + grid.map(x => x + " 0 1").join("\n") + "\n"),
               "The experiment declares a Gaussian variance of 25 and all Lorentzian contributions exactly zero");
        verify(Session.openProject(folder),
               "The zero-width witness opens before generating its fit input: " + Session.lastError);
        const project = Session.project;
        let rows;
        tryVerify(() => {
            rows = Probe.rows(project.currentExperiment.pattern);
            return rows.length === grid.length && rows.every(row => Number.isFinite(row.intensityCalc)) &&
                rows.some(row => row.intensityCalc > 0) && !project.calculating;
        }, 15000, "The authored TOF interval actually contains a calculated Bragg peak");
        const measured = rows.map((row, i) => grid[i] + " " + row.intensityCalc + " 1").join("\n") + "\n";
        Session.closeProject();
        // The fit input equals its authored zero-width starting profile. The
        // zero oracle follows from the width terms, independently of intensity.
        verify(SettingsProof.write(folder, path, model + measured), "The supplied observations admit an exactly zero fitted term");
        if (scan)
            verify(SettingsProof.write(folder, "scan/1-zero.xye", measured) &&
                   SettingsProof.write(folder, "analysis/analysis.edi",
                       '_edi.schema_version 3\n_fitting_mode.type sequential\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern "*.xye"\n'),
                   "The same boundary is measured in a real one-point TOF scan");
        return folder;
    }

    function checkLorentzFinding(witness, marked, where) {
        compare(witness.u.item.value, 0, "The Lorentzian term is exactly zero " + where);
        tryVerify(() => {
            const red = String(witness.u.color) === String(Style.Colors.red);
            const warning = /Lorentzian/i.test(witness.u.item.domainWarning);
            const lines = Probe.rows(Session.loadWarnings).filter(entry =>
                /After the fit,.*Lorentzian/i.test(entry.message) && /bank/i.test(entry.message) && /phase/i.test(entry.message));
            return red === marked && warning === marked && lines.length === (marked ? 1 : 0);
        }, 6000, "The zero-width verdict and its Messages line follow the held fit " + where);
        verify(String(witness.w.color) !== String(Style.Colors.red), "The positive Gaussian remains unmarked " + where);
    }

    // Review 13 F4: neither a fixed earlier candidate nor extracted intensities
    // identify the ordinary parameters varied by the held result.
    function test_exact_zero_refit_keeps_its_width_verdict_data() {
        return [{tag: "from-solution", pawley: false}, {tag: "with-pawley-extraction", pawley: true}];
    }

    function test_exact_zero_refit_keeps_its_width_verdict(data) {
        const names = ["broad_lorentz_gamma_0", "broad_gauss_sigma_0"];
        const folder = zeroLorentzWitness(true, false, true, data.pawley);
        verify(Session.openProject(folder), "The authored matched-reflection input opens for the two fits");
        let witness = widthControls(folder, names);
        verify(witness.u.item.free && witness.w.item.free, "The first fit varies both width candidates");
        waitForWidthFit(witness.project);
        verify(["success", "noStep", "maxIterations"].includes(witness.project.fit.outcome),
               "The first fit leaves an adopted solution for the refit");
        checkLorentzFinding(witness, true, "at the first exact solution");
        witness.w.item.free = false;
        tryVerify(() => witness.project.readyForEdit() && !witness.w.item.free && witness.u.item.free, 10000,
                  "The Gaussian candidate is fixed before only the Lorentzian ordinary term is refitted");
        compare(witness.u.item.value, 0, "The refit actually starts at the authored zero boundary");
        waitForWidthFit(witness.project);
        verify(["success", "noStep", "maxIterations"].includes(witness.project.fit.outcome),
               "The refit from the existing solution publishes a completed result");
        checkLorentzFinding(witness, true, "after the refit with the other candidate fixed");
        witness.u.item.free = false;
        tryVerify(() => witness.project.readyForEdit(), 10000, "The next-fit hold settles without refitting");
        let saveRequested = false;
        tryVerify(() => {
            if (!saveRequested)
                saveRequested = Session.save() || !/while a fit is being finished|still being published/i.test(Session.lastError);
            return saveRequested && !witness.project.modified &&
                fitRecord(folder).includes("_fit_result.result_kind");
        }, 15000, "The later Free choice and actual second fit reach the ordinary saved file");
        const analysis = SettingsProof.text(folder, "analysis/analysis.edi");
        const memberLoop = analysis.split(/\n(?:\s*\n)+/).find(block =>
            /^_fit_result_parameter\.id$/m.test(block));
        verify(memberLoop, "The solver's varied identities are filed separately from the Undo start rows");
        verify(memberLoop.split("\n").some(row => /\bbroad_lorentz_gamma_0\b/.test(row) &&
            Number(row.trim().split(/\s+/)[1]) === 0),
               "The last fit declares its Lorentzian member even though it ends at its start");
        verify(!/\bbroad_gauss_sigma_0\b/.test(memberLoop),
               "The fixed second candidate is absent from the last fit's member list");
        if (data.pawley)
            verify(/_extracted_intensity\.f_squared/.test(SettingsProof.text(folder, "experiments/bank.edi")),
                   "The Pawley route keeps extracted intensity rows in the saved bank");
        checkLorentzFinding(witness, true, "after saving the refit with both next-fit boxes fixed");
        Session.closeProject();
        verify(Session.openProject(folder), "The ordinary reader reopens the refit and its chosen Free flags");
        witness = widthControls(folder, names);
        verify(!witness.u.item.free && !witness.w.item.free, "Neither next-fit box can explain the reopened mark");
        checkLorentzFinding(witness, true, "after reopening the exact-zero refit");
        if (!data.pawley) {
            tryVerify(() => witness.project.readyForEdit() && !witness.project.fit.available, 8000,
                      "The held Lorentzian result has no free parameters for the refused attempt");
            const before = fitRecord(folder);
            checkRefusalWithoutFreeParameters(witness.project, witness.project.fit.outcome);
            checkLorentzFinding(witness, true, "after the refused attempt with no held member free");
            compare(fitRecord(folder), before, "The refusal writes no replacement for the held fit");
        }
    }

    function test_old_zero_width_project_explains_the_missing_fit_members_data() {
        return [{tag: "legacy-missing-list", listed: false},
                {tag: "recorded-empty-list", listed: true}];
    }

    function test_old_zero_width_project_explains_the_missing_fit_members(data) {
        const names = ["broad_lorentz_gamma_0", "broad_gauss_sigma_0"];
        const folder = zeroLorentzWitness(false, false);
        const file = "analysis/analysis.edi";
        const legacy = "_edi.schema_version 3\n_fitting_mode.type single\n" +
            "_fit_result.result_kind deterministic\n_fit_result.success true\n" +
            "_fit_result.n_parameters 1\n_fit_result.n_free_parameters 1\n" +
            "_fit_result.covariance_available false\nloop_\n_fit_parameter.id\n" +
            "_fit_parameter.start_value\n_fit_parameter.start_uncertainty\n_fit_parameter.start_tied\n" +
            "bank.broad_lorentz_gamma_0 0 . .\n";
        const list = "\nloop_\n_fit_result_parameter.id\n_fit_result_parameter.value\n" +
            "_fit_result_parameter.uncertainty\n. . .\n";
        verify(SettingsProof.write(folder, file, legacy + (data.listed ? list : "")),
               "The authored fit has a plausible start row and an empty or missing member list");
        verify(Session.openProject(folder), "The ordinary reader can reopen the fit with the authored member list");
        const witness = widthControls(folder, names);
        verify(!witness.u.item.free && !witness.u.item.hasUncertainty && !witness.u.item.suUndefined,
               "The old bare fixed width gains neither a numerical uncertainty nor a fitted-unknown label");
        checkLorentzFinding(witness, false, "when the zero width is not recorded as fitted");
        const diagnosis = () => Probe.rows(Session.loadWarnings).filter(entry =>
            /does not record.*(?:varied|fitted)/i.test(entry.message) && /new fit/i.test(entry.message)).length;
        tryCompare(witness.project, "calculating", false, 6000, "The held result finishes publishing its verdict");
        tryVerify(() => diagnosis() === (data.listed ? 0 : 1), 6000,
                  "Only the missing list gives one Messages line explaining why a new fit is needed");
        const metadata = "project.edi";
        const oldMetadata = SettingsProof.text(folder, metadata);
        witness.project.title = "Member list round-trip";
        verify(Session.save(), "A normal Save writes the edited project title alongside the held fit");
        tryVerify(() => !witness.project.saving && SettingsProof.text(folder, metadata) !== oldMetadata,
                  15000, "The Save of the held fit actually reaches disk");
        const written = SettingsProof.text(folder, file);
        compare(written.includes("_fit_result_parameter.id"), data.listed,
                "Save preserves the distinction between an explicitly empty list and a missing list");
        if (data.listed)
            verify(/^\.\s+\.\s+\.$/m.test(written), "An explicitly empty result writes the empty-list sentinel");
    }

    function checkStoredScanWidthStates(folder, names) {
        const resultsPath = "analysis/results.csv";
        const membersPath = "analysis/results_members.csv";
        const original = SettingsProof.text(folder, resultsPath);
        const originalMembers = SettingsProof.text(folder, membersPath);
        const [header, result] = original.trim().split("\n");
        const columns = header.split(",");
        const cells = result.split(",");
        const success = columns.indexOf("fit_result.success");
        const termination = columns.indexOf("fit_result.termination");
        const loss = columns.indexOf("fit_result.reduced_chi_square");
        const number = columns.findIndex(name => /\bbroad_lorentz_gamma_0$/.test(name));
        const su = columns.findIndex(name => /\bbroad_lorentz_gamma_0\.uncertainty$/.test(name));
        verify([success, termination, loss, number, su].every(index => index >= 0),
               "The ordinary scan result names its outcome and the Lorentzian value and uncertainty");
        compare(cells[success], "True", "The captured positive control comes from a successful fit");
        compare(Number(cells[number]), 0, "The retained exact-zero value can trigger the member-dependent mark");
        const [memberHeader, ...memberRows] = originalMembers.trim().split("\n");
        compare(memberRows.length, 1, "The scan's sole free direction is the Lorentzian term");
        const member = memberRows[0].split(",");
        compare(member[0], cells[0], "The saved member belongs to the measured point under test");
        verify(/\bbroad_lorentz_gamma_0$/.test(member[1]), "The written member is the witnessed width");

        const writeAndOpen = (rows, evidence) => {
            Session.closeProject();
            verify(SettingsProof.write(folder, resultsPath, header + "\n" + rows.join(",") + "\n") &&
                   SettingsProof.write(folder, membersPath, memberHeader + "\n" + evidence.join(",") + "\n"),
                   "The results and membership encode the same measured point");
            verify(Session.openProject(folder), "The ordinary reader opens the authored scan outcome: " + Session.lastError);
            const loaded = widthControls(folder, names);
            chooseWidthScanPoint(loaded.project, 0);
            return widthControls(folder, names);
        };
        cells[su] = "0";
        member[3] = "0";
        let shown = writeAndOpen(cells, member);
        checkLorentzFinding(shown, true, "with a successful recorded member at known zero");
        verify(shown.u.item.hasUncertainty && shown.u.item.uncertainty === 0 && !shown.u.item.suUndefined,
               "A numerical zero on the successful recorded member is a real known uncertainty");

        shown = writeAndOpen(cells, [cells[0], "", "", ""]);
        checkLorentzFinding(shown, false, "with the same zero but an explicitly empty membership list");
        verify(!shown.u.item.hasUncertainty && !shown.u.item.suUndefined,
               "The older numeric zero placeholder has no uncertainty when the parameter was not varied");

        cells[success] = "False";
        cells[termination] = "refused";
        cells[loss] = "nan";
        cells[su] = "nan";
        member[3] = "nan";
        shown = writeAndOpen(cells, member);
        tryCompare(shown.project.fit, "scanFailed", 1, 6000, "The scan's point is classified as a refusal");
        checkLorentzFinding(shown, false, "when the sidecar names only a refused attempt");
        verify(!shown.u.item.hasUncertainty && !shown.u.item.suUndefined,
               "The named refused attempt supplies no fitted uncertainty to the displayed value");
        Session.closeProject();
        verify(SettingsProof.write(folder, resultsPath, original) &&
               SettingsProof.write(folder, membersPath, originalMembers),
               "The original successful result is restored for the legacy control");
    }

    function test_held_zero_width_is_independent_of_the_next_free_box_data() {
        const cases = [];
        for (const scan of [false, true])
            for (const fitted of [false, true])
                cases.push({tag: (scan ? "scan-" : "plain-") + (fitted ? "fitted-then-fixed" : "fixed-then-free"),
                            scan, fitted});
        return cases;
    }

    function test_held_zero_width_is_independent_of_the_next_free_box(data) {
        const names = ["broad_lorentz_gamma_0", "broad_gauss_sigma_0"];
        const folder = zeroLorentzWitness(data.fitted, data.scan);
        verify(Session.openProject(folder), "The measured zero-width input opens through the ordinary reader");
        let witness = widthControls(folder, names);
        if (data.scan)
            chooseWidthScanPoint(witness.project, 0);
        compare(witness.u.item.free, data.fitted, "The first fit starts with the authored Lorentzian Free selection");
        if (data.scan) {
            witness.project.fit.start();
            tryVerify(() => !witness.project.fit.running && witness.project.fit.scanFitted === 1,
                      15000, "The held scan point has an actual fitted result");
            chooseWidthScanPoint(witness.project, 0);
            witness = widthControls(folder, names);
        } else {
            waitForWidthFit(witness.project);
            verify(["success", "maxIterations", "noStep"].includes(witness.project.fit.outcome),
                   "The first ordinary fit adopts the exact-zero result");
        }
        if (!data.scan) {
            let requested = false;
            tryVerify(() => {
                if (!requested && witness.project.readyForEdit())
                    requested = Session.save() || !/while a fit is being finished/i.test(Session.lastError);
                return requested && fitRecord(folder).includes("_fit_result_parameter.id") && witness.project.readyForEdit();
            }, 15000, "The solver's fitted member loop reaches disk independently of the Undo start rows");
        }
        let varied;
        if (data.scan) {
            verify(SettingsProof.fileObservation(folder, "analysis/results_members.csv").exists,
                   "The completed point publishes its membership file alongside the result");
            const [header, ...rows] = SettingsProof.text(folder, "analysis/results_members.csv").trim().split("\n");
            compare(header, "point,parameter,value,uncertainty", "The scan publishes a separate membership record");
            const point = SettingsProof.text(folder, "analysis/results.csv").trim().split("\n")[1]?.split(",")[0];
            verify(point && rows.length > 0 && rows.every(row => row.split(",")[0] === point),
                   "Membership is attached to the measured file's fit");
            varied = rows.some(row => /\bbroad_lorentz_gamma_0$/.test(row.split(",")[1]));
        } else {
            const membership = fitRecord(folder).split(/\n(?:\s*\n)+/).find(block =>
                /^_fit_result_parameter\.id$/m.test(block));
            verify(membership, "The ordinary result provides a member loop before the next-fit choice changes");
            varied = /\bbroad_lorentz_gamma_0\b/.test(membership);
        }
        compare(varied, data.fitted,
                "The saved fit or point row proves whether the held fit varied the zero Lorentzian");
        checkLorentzFinding(witness, data.fitted, "before changing Free");
        const popup = Ui.parameterPopup(test, witness.u);
        const free = Ui.parameterPopupItem(test, witness.u, popup, "free");
        verify(free && free.enabled && free.checked === data.fitted,
               "The ordinary popup exposes the held term's current Free box");
        const point = Ui.clickPoint(free);
        verify(point !== null, "The Free box has a real pointer target");
        mouseClick(free, point.x, point.y);
        if (popup.visible)
            popup.close();
        tryVerify(() => witness.u.item.free === !data.fitted && witness.project.readyForEdit(), 8000,
                  "The actual Free option changes for the next fit without starting it");
        checkLorentzFinding(witness, data.fitted, "after changing Free");
        Session.save();
        tryVerify(() => !witness.project.modified && !witness.project.saving, 15000, "The changed Free flag reaches an ordinary Save");
        checkLorentzFinding(witness, data.fitted, "after Save");
        Session.closeProject();
        verify(Session.openProject(folder), "The edited Free choice and held result reopen together");
        witness = widthControls(folder, names);
        if (data.scan) {
            chooseWidthScanPoint(witness.project, 0);
            witness = widthControls(folder, names);
        }
        compare(witness.u.item.free, !data.fitted, "Reopen keeps the edited Free choice for the next fit");
        checkLorentzFinding(witness, data.fitted, "after reopening with the next Free choice");
        if (data.scan && data.fitted) {
            checkStoredScanWidthStates(folder, names);
            verify(SettingsProof.remove(folder, "analysis/results_members.csv"),
                   "Removing just the sidecar makes the fitted point a legacy result");
            verify(Session.openProject(folder), "The original scan values still open without the sidecar");
            witness = widthControls(folder, names);
            chooseWidthScanPoint(witness.project, 0);
            witness = widthControls(folder, names);
            checkLorentzFinding(witness, false, "when the older scan cannot identify its members");
            tryVerify(() => Probe.rows(Session.loadWarnings).filter(entry =>
                /does not record.*(?:varied|fitted)/i.test(entry.message) && /new fit/i.test(entry.message)).length === 1,
                      6000, "One Messages line explains why the older scan cannot judge membership");
        }
    }

    // Review 11 F2: the ordinary adopting Save really changes the diagnosed term.
    function test_adopting_save_keeps_a_rounded_width_and_its_message_together() {
        const before = widthWitness(-0.065, false, true);
        checkCleanWidth(before, "before the ordinary width fit");
        waitForWidthFit(before.project);
        verify(["success", "maxIterations", "noStep"].includes(before.project.fit.outcome),
               "The fitted Gaussian has a valid Bragg shell and an adopted result");
        checkGaussianFinding(before);
        tryVerify(() => before.project.readyForEdit(), 8000, "The adopted width is ready for Save");
        const fitted = before.u.item.value;
        verify(before.u.item.hasUncertainty && before.u.item.uncertainty > 0,
               "The diagnosed U is itself fitted and has the s.u. that governs its saved rounding");
        shellAndTail(fitted, before.w.item.value, "before Save");
        Session.save();
        let saved;
        tryVerify(() => {
            saved = widthOnDisk(before.folder);
            return Number.isFinite(saved) && saved !== -0.065 && saved !== fitted &&
                before.project.readyForEdit() && before.u.item.value === saved;
        }, 12000, "Save writes a different numerical U and adopts that rounded value into the displayed project");
        shellAndTail(saved, before.w.item.value, "after Save");
        checkGaussianFinding(widthControls(before.folder));

        Session.closeProject();
        verify(Session.openProject(before.folder), "The same project and saved fitted record reopen through Session");
        const reopened = widthControls(before.folder);
        compare(reopened.u.item.value, saved, "Reopen shows the genuinely changed U from the saved file");
        shellAndTail(reopened.u.item.value, reopened.w.item.value, "after reopen");
        checkGaussianFinding(reopened);
    }

    function test_an_unstarted_fit_refusal_preserves_the_shown_width_verdict() {
        const witness = widthWitness(-0.07);
        waitForWidthFit(witness.project);
        verify(["success", "maxIterations", "noStep"].includes(witness.project.fit.outcome),
               "The old adopted fitted result is on view before the refused attempt");
        checkGaussianFinding(witness);
        const shown = witness.project.fit.outcome;
        let scale = Probe.rows(witness.project.parameters).find(row =>
            row.parameter?.uid === "linked_structure.scale")?.parameter;
        verify(scale && scale.free, "The held width result started with exactly its one free scale");
        scale.free = false;
        tryVerify(() => witness.project.readyForEdit() && !witness.project.fit.available, 8000,
                  "Unchecking the only free parameter makes the next fit unavailable");
        checkGaussianFinding(widthControls(witness.folder));

        checkRefusalWithoutFreeParameters(witness.project, shown);
        checkGaussianFinding(witness);
    }

    function checkRefusalWithoutFreeParameters(project, shown) {
        fitRefusal.target = project.fit;
        fitRefusal.clear();
        try {
            project.fit.start();
            tryCompare(fitRefusal, "count", 1, 2000, "The next ordinary fit request is refused before a worker starts");
            verify(/at least one free parameter/i.test(fitRefusal.signalArguments[0][0]),
                   "The refusal is the lack of a free parameter, with the shown model unchanged");
            compare(project.fit.running, false, "The refused attempt never runs");
            compare(project.fit.outcome, shown, "The prior fitted result remains the shown result");
        } finally {
            fitRefusal.target = null;
        }
    }

    function test_scan_defers_width_judgment_until_the_run_has_ended() {
        const scan = widthWitness(-0.07, true);
        const project = scan.project;
        chooseWidthScanPoint(project, 0);
        checkCleanWidth(widthControls(scan.folder), "before the scan starts");
        verify(SettingsProof.armScanStop(project), "The ordinary scan worker can be observed while its first file is held");
        try {
            project.fit.start();
            tryVerify(() => project.fit.running && SettingsProof.scanStopReady(project), 8000,
                      "The genuine scan is running before any point has a published result");
            checkCleanWidth(scan, "while the scan is running and its first point has no result");
        } finally {
            SettingsProof.releaseScanStop();
            tryVerify(() => SettingsProof.clearScanStop(), 8000, "The real scan leaves its held-file observation");
        }
        tryVerify(() => !project.fit.running && project.fit.scanFitted === 2, 20000,
                  "The real scan reaches its end with both measured points");
        chooseWidthScanPoint(project, 0);
        checkGaussianFinding(widthControls(scan.folder));
        chooseWidthScanPoint(project, 1);
        checkCleanWidth(widthControls(scan.folder), "after a completed scan shows its physical control point");
        chooseWidthScanPoint(project, 0);
        checkGaussianFinding(widthControls(scan.folder));
    }

    function test_stopping_a_running_fit_keeps_the_older_shown_verdict() {
        const witness = widthWitness(-0.065, false, true, 1000);
        const project = witness.project;
        waitForWidthFit(project);
        verify(["success", "maxIterations", "noStep"].includes(project.fit.outcome),
               "An actual earlier fit supplies the held width verdict");
        checkGaussianFinding(witness);
        const scale = () => Probe.rows(project.parameters).find(row =>
            row.parameter?.uid === "linked_structure.scale")?.parameter;
        const held = scale()?.value;
        verify(Number.isFinite(held) && held !== 0.7,
               "The visible scale is the earlier fit's result and differs from the authored start");
        const offset = Probe.rows(project.parameters).find(row =>
            row.parameter?.uid === "instrument.calib_twotheta_offset")?.parameter;
        verify(offset && !offset.free, "The second attempt can fit the previously fixed zero offset");
        offset.free = true;
        tryVerify(() => project.readyForEdit() && project.fit.available, 8000,
                  "The enlarged free set settles before the second ordinary attempt");
        let stoppedAtWorker = false;
        const stopAtAdmission = () => {
            if (!stoppedAtWorker && project.fit.running) {
                stoppedAtWorker = true;
                project.fit.cancel();
            }
        };
        project.fit.runningChanged.connect(stopAtAdmission);
        try {
            project.fit.start();
            verify(project.fit.running, "The second ordinary attempt starts a native worker");
            verify(stoppedAtWorker, "Stop is sent as the real fit enters its running state");
            tryVerify(() => !project.fit.running && project.fit.outcome === "stopped", 20000,
                      "The worker acknowledges Stop without replacing the shown result");
            compare(scale()?.value, held, "The shown scale still comes from the earlier fit");
            checkGaussianFinding(widthControls(witness.folder));
        } finally {
            project.fit.runningChanged.disconnect(stopAtAdmission);
        }
    }

    function test_unreadable_scan_point_leaves_the_previous_width_verdict_on_view() {
        const scan = widthWitness(-0.07, true);
        const project = scan.project;
        project.fit.start();
        tryVerify(() => !project.fit.running && project.fit.scanFitted === 2, 20000,
                  "Both source files have a real fitted row before one becomes unreadable");
        chooseWidthScanPoint(project, 1);
        checkCleanWidth(widthControls(scan.folder), "while the still readable short-range point is shown");
        chooseWidthScanPoint(project, 0);
        const marked = widthControls(scan.folder);
        checkGaussianFinding(marked);
        const missing = "scan/2-clean.xye";
        const clean = SettingsProof.text(scan.folder, missing);
        verify(SettingsProof.remove(scan.folder, missing), "The short-range point's actual file is removed after fit");
        const previousError = project.lastError;
        project.currentExperimentIndex = 1;
        tryVerify(() => !project.calculating && project.lastError !== previousError &&
                  /2-clean\.xye|could not be shown|could not.*(?:open|read)|not found/i.test(project.lastError),
                  12000, "Selecting the failed point reaches a real file-read refusal");
        checkGaussianFinding(marked);
        const refused = Ui.itemsWithProperty(Ui.windowRoot(app), "owner").map(item => item.owner)
            .find(owner => owner?.objectName === "change.error" && owner.visible);
        if (refused)
            refused.accept();
        verify(SettingsProof.write(scan.folder, missing, clean), "Restore the exact short-range source as a recovery control");
        chooseWidthScanPoint(project, 1);
        checkCleanWidth(widthControls(scan.folder), "after the formerly unreadable point really comes into view");
    }

    function test_fit_refused_for_width_marks_its_cause() {
        // For U=-1 and W=0.15 the first shell itself has negative Gaussian width squared.
        const witness = widthWitness(-1);
        verify(!witness.u.item.domainWarning.includes("Gaussian"),
               "The bank has no fit diagnosis before the user attempts Fit");
        waitForWidthFit(witness.project);
        compare(witness.project.fit.outcome, "failed", "The calculation refuses the fit with the impossible reflection width");
        compare(witness.u.item.value, -1, "Refusal leaves the value that caused it in place");
        checkGaussianFinding(witness);
    }

    function seedPawleyRows(copy) {
        const fields = ["structure_id", "index_h", "index_k", "index_l", "f_squared"];
        for (const bank of ["first", "second"]) {
            const file = "experiments/" + bank + ".edi";
            const source = SettingsProof.text(copy, file);
            const category = bank === "first" ? "_extracted_intensity." : "_edi_extracted_intensity.";
            const loop = fields.map(field => category + field).join("\n");
            verify(SettingsProof.write(copy, file, source + "\nloop_\n" + loop + "\nalpha 1 0 0 7.5\nbeta 1 0 0 4.25\n"), "Each bank starts with one unmarked hkl for each Pawley structure");
        }
    }

    function press(item) {
        verify(item !== null && item !== undefined && item.enabled, "The actual visible acceptance control is available for pointer input");
        const target = Ui.target(item);
        Ui.scrollIntoView(target);
        let at = null;
        tryVerify(() => {
            at = Ui.clickPoint(target);
            for (let parent = target; parent; parent = parent.parent)
                if (parent.moving === true || isPolishScheduled(parent)) return false;
            return at !== null;
        }, 5000, "The scrolled control and its containing layouts settle at an exposed pointer target");
        let delay = 0;
        for (let parent = item.parent; parent; parent = parent.parent) {
            if (typeof parent.pressDelay === "number")
                delay = Math.max(delay, parent.pressDelay + 1);
        }
        mouseClick(target, at.x, at.y, Qt.LeftButton, Qt.NoModifier, delay);
    }

    function rowAt(table, index) {
        table.positionViewAtIndex(index, ListView.Contain);
        table.forceLayout();
        tryVerify(() => table.itemAtIndex(index) !== null, 2000, "The actual table renders the requested data row");
        return table.itemAtIndex(index);
    }

    readonly property var methods: ["Rietveld", "Le Bail", "Pawley"]

    function structureChip(index, axis) {
        const table = findChild(Ui.page(app), "structures.list");
        verify(table !== null, "The Structure page uses its real Structures table");
        const row = rowAt(table, index);
        const name = "structures." + axis + "." + index;
        const matches = Render.descendants(row).filter(item => item.visible && item.objectName === name);
        compare(matches.length, 1, "The row offers exactly one visible " + axis + " chip");
        return matches[0];
    }

    function chipMenu(chip, options) {
        press(chip);
        const menu = findChild(chip, chip.objectName + ".menu");
        verify(menu, "The clicked chip owns its dropdown");
        tryCompare(menu, "opened", true, 2000, "The actual options open on pointer input");
        compare(Array.from({
            length: menu.count
        }, (_, index) => menu.itemAt(index).text), options, "The dropdown offers all independently specified choices in order");
        return menu;
    }

    function choose(index, method) {
        const chip = structureChip(index, "calculation");
        const menu = chipMenu(chip, methods);
        const entry = menu.itemAt(methods.indexOf(method));
        const token = method.toLowerCase().replace(" ", "_");
        compare(entry.objectName, chip.objectName + ".option." + token, "The clicked option belongs to this Calculation cell");
        press(entry);
        tryCompare(chip, "token", token, 2000, "The clicked method becomes the selected Calculation");
        verify(Render.texts(chip).some(item => item.text === method), "The selected Calculation is painted on the closed chip");
        tryCompare(Session.project, "calculating", false, 10000, "The real method edit completes its update");
    }

    function atomGroups() {
        const visible = Render.descendants(Ui.page(app)).filter(item => item.visible && item.shown !== false);
        return ["atom_site", "atom_site_aniso", "atom_site_moment"].filter(id => visible.some(item => item.objectName === "group." + id));
    }

    function tagChip(root, label) {
        return Render.descendants(root).find(item => item.visible && item.radius > 0 && item.label === label);
    }

    function checkChipWidth(chip, selected, options, labels = options) {
        const arrowText = Style.Fonts.icon("fa-solid:caret-down").text;
        const arrow = Render.texts(chip).find(item => item.text === arrowText);
        verify(arrow, "The rendered Structure or Calculation cell reserves room for a caret");
        const tag = tagChip(chip, selected);
        verify(tag, "The closed cell paints the current option as a chip");
        const label = Render.texts(tag).find(item => item.text === selected);
        verify(label, "The selected chip paints the option's label");
        selectorInk.font = label.font;
        const left = tag.mapToItem(chip, 0, 0).x;
        const arrowLeft = arrow.mapToItem(chip, 0, 0).x;
        const gap = arrowLeft - left - tag.width;
        const labelWidth = label.width - (label.leftPadding || 0) - (label.rightPadding || 0);
        verify(labelWidth + 1 >= selectorInk.advanceWidth(selected) && !label.truncated && gap >= 0,
               "The selected chip paints the full label without overlapping the caret");
        const menu = chipMenu(chip, options);
        const optionWidths = labels.map((label, index) => {
            const candidate = tagChip(menu.itemAt(index), label);
            verify(candidate, "Each option renders its own chip: " + label);
            return candidate.width;
        });
        verify(chip.width + 1 >= left + Math.max(...optionWidths) + gap + arrow.width,
               "The cell fits its widest approved chip and caret without truncation");
        keyClick(Qt.Key_Escape);
        tryCompare(menu, "visible", false, 2000, "The measured menu is dismissed before the next cell");
    }

    function test_calculation_column_and_magnetic_atom_content() {
        const location = openProject("tests/fixtures/magnetic_stall/frame");
        const structureFile = "structures/cosio.edi";
        const structurePage = page("structure");
        const groups = ["atom_site", "atom_site_aniso", "atom_site_moment"];
        compare(atomGroups(), groups, "Magnetic Rietveld shows atoms, ADPs and moments");
        const table = findChild(structurePage, "structures.list");
        verify(table && table.headerItem, "The Structures table and header are rendered");
        const headers = Render.descendants(table.headerItem).filter(item => item.visible);
        const header = name => headers.find(item => item.text === name);
        const nameHeading = header("Name");
        const structureHeading = header("Structure");
        const calculationHeading = header("Calculation");
        const modesHeading = header("Modes");
        verify(nameHeading && structureHeading && calculationHeading && modesHeading, "The Structures table visibly labels Name, Structure, Calculation and Modes");
        const x = item => item.mapToItem(table.headerItem, 0, 0).x;
        verify(x(nameHeading) < x(structureHeading) && x(structureHeading) < x(calculationHeading) && x(calculationHeading) < x(modesHeading), "The rendered columns follow the approved Structure, Calculation and Modes order after Name");
        const calculation = structureChip(0, "calculation");
        compare(calculation.token, "rietveld", "A saved structure with no method defaults to Rietveld");
        verify(tagChip(calculation, "Rietveld"), "The default calculation is visible as a Rietveld chip");
        verify(Session.save(), "The original Rietveld project saves through the app");
        const before = SettingsProof.text(location, structureFile);
        verify(before.includes("_atom_site.id") && before.includes("_atom_site_moment."), "The saved byte control contains the authored atoms and moments");
        for (const method of ["Le Bail", "Pawley"]) {
            choose(0, method);
            tryVerify(() => atomGroups().length === 0, 2000, "Profile matching hides the atom-site, ADP and moment groups");
            verify(Session.save(), "The selected profile-matching method saves through the app");
            const token = method.toLowerCase().replace(" ", "_");
            const saved = SettingsProof.text(location, structureFile);
            verify(new RegExp("^_structure\\.calc_method\\s+" + token + "\\s*$", "m").test(saved), "The chosen method is saved under the canonical native structure item");
            choose(0, "Rietveld");
            tryVerify(() => JSON.stringify(atomGroups()) === JSON.stringify(groups), 2000, "Switching back returns the three rendered atom groups");
            verify(Session.save(), "The restored Rietveld method saves through the app");
            compare(SettingsProof.text(location, structureFile), before, "Switching back preserves the saved Rietveld structure, including every atom, ADP and moment");
        }
    }

    function test_structure_and_calculation_columns_fit_widest_options() {
        app.width = 800;
        openProject("tests/fixtures/magnetic_stall/frame");
        const table = findChild(page("structure"), "structures.list");
        verify(table && waitForPolish(table), "The narrow Structures table completes layout before measuring the selectors");
        const kind = structureChip(0, "structure");
        compare(kind.token, "magnetic", "The widest Structure option is selected and rendered");
        checkChipWidth(kind, "magnetic", ["Crystal", "Magnetic"], ["crystal", "magnetic"]);
        checkChipWidth(structureChip(0, "calculation"), "Rietveld", methods);
    }

    function linkedTable() {
        const experimentPage = page("experiment");
        Ui.expandGroup(test, Probe, app, "group.linked_structure");
        const table = findChild(experimentPage, "linkedStructure.list");
        verify(table && table.count === 2, "The experiment displays both independently linked phases");
        return table;
    }

    function test_rietveld_powder_project_keeps_editable_scales() {
        openProject("tests/fixtures/powder_calculation/two_banks");
        const table = linkedTable();
        for (let index = 0; index < table.count; ++index) {
            const scale = findChild(rowAt(table, index), "linkedStructure.scale." + index);
            verify(scale && scale.visible && scale.enabled && scale.item.fittable, "A phase in the ordinary Rietveld project retains its editable scale");
        }
    }

    function test_experiment_scale_and_weight_fraction() {
        openProject("tests/fixtures/powder_calculation/two_banks", {
            "alpha": "le_bail"
        });
        const table = linkedTable();
        const scale = findChild(rowAt(table, 0), "linkedStructure.scale.0");
        const control = findChild(rowAt(table, 1), "linkedStructure.scale.1");
        verify(scale && scale.visible && scale.enabled, "The Le Bail phase still displays its held scale value");
        verify(!scale.item.fittable, "The Le Bail scale is ineligible for fitting");
        verify(/Le Bail|profile match|intensit/i.test(String(scale.item.fitReason)), "The disabled Free control names intensity extraction in its reason");
        const popup = Ui.parameterPopup(test, scale, Qt.LeftButton);
        const toggle = Ui.parameterPopupItem(test, scale, popup, "free");
        verify(toggle && !toggle.enabled, "The real Le Bail scale Free checkbox is disabled");
        keyClick(Qt.Key_Escape);
        tryCompare(popup, "opened", false, 2000, "The linked scale editor closes before comparing rows");
        verify(control && control.visible && control.enabled && control.item.fittable, "The other phase in the same experiment keeps its normal Rietveld scale");
        for (let index = 0; index < table.count; ++index) {
            const fraction = findChild(rowAt(table, index), "linkedStructure.weightFraction." + index);
            compare(fraction.shownValue, "—", "The experiment with a Le Bail link has no displayed weight fractions");
        }
        const rows = analysisRows(analysisTable());
        for (const category of ["atom_site.", "linked_structure.scale"]) {
            const names = rows.filter(row => String(row.uid).startsWith(category)).map(row => row.fullName);
            verify(names.some(name => /\bbeta\b/.test(name)), "The Rietveld neighbour keeps its Analysis parameters in " + category);
            verify(!names.some(name => /\balpha\b/.test(name)), "The Le Bail phase adds no Analysis parameters in " + category);
        }
    }

    function analysisTable() {
        const analysis = page("analysis");
        const table = findChild(analysis, "parameters.list");
        verify(table, "Analysis displays the actual Parameters table");
        return table;
    }

    function analysisRows(table) {
        return Probe.rows(table.sourceModel).map(row => row.parameter);
    }

    function selectorOptions(root, suffix) {
        const selector = findChild(root, "parameters." + suffix);
        verify(selector && selector.count > 0, "Analysis shows the populated " + suffix + " selector");
        return Array.from({length: selector.count}, (_, index) => selector.textAt(index));
    }

    function methodIdle(parameter) {
        const uid = String(parameter.uid);
        return /^(?:atom_site(?:_aniso|_moment)?|magnetic_form_factor|absorption)\./.test(uid) || uid === "linked_structure.scale";
    }

    function test_analysis_hides_unused_rows_and_restores_their_flags() {
        openProject("tests/fixtures/magnetic_stall/frame");
        const describe = rows => rows.map(row => JSON.stringify([row.fullName, row.free])).sort();
        let table = analysisTable();
        const initial = analysisRows(table);
        const idle = initial.filter(methodIdle);
        for (const name of ["atom_site.", "atom_site_moment.", "linked_structure.scale"])
            verify(idle.some(row => String(row.uid).startsWith(name)), "Rietveld loads the original category witness " + name);
        verify(idle.some(row => /\.adp_iso$/.test(String(row.uid)) && row.free), "The saved displacement witness has a free flag to preserve");
        verify(idle.some(row => row.free) && idle.some(row => !row.free), "Rietveld starts with both set and clear flags on the unused fields");
        const admitted = describe(initial.filter(row => !methodIdle(row)));
        const before = describe(initial);
        const selectors = () => ["datablock", "category", "variability"].map(name => selectorOptions(Ui.page(app), name));
        const beforeOptions = selectors();
        const rootCounts = options => options.map(values => Number(values[0].match(/\((\d+)\)$/)?.[1]));
        compare(rootCounts(beforeOptions), [initial.length, initial.length, initial.length], "Every unfiltered Rietveld selector counts the whole table");
        for (const method of ["Le Bail", "Pawley"]) {
            page("structure");
            choose(0, method);
            table = analysisTable();
            const contents = describe(analysisRows(table));
            const missing = admitted.filter(row => !contents.includes(row));
            const extra = contents.filter(row => !admitted.includes(row));
            tryCompare(table, "count", admitted.length, 2000,
                       "Extraction removes unused fields from the actual table. Missing " + missing.join(", ") + "; extra " + extra.join(", "));
            compare(describe(analysisRows(table)), admitted, "The extraction table retains every other parameter and excludes each unused identity");
            const options = selectors();
            compare(rootCounts(options), [admitted.length, admitted.length, admitted.length], "All three selector totals exclude every unused field");
            verify(!options[1].some(label => /Atomic (?:coordinates|occupancies|displacement)|Magnetic moments|Linked structures|Atom sites/.test(label)),
                   "No selector category counts hidden atomic, displacement, magnetic or scale parameters");
            page("structure");
            choose(0, "Rietveld");
            table = analysisTable();
            tryCompare(table, "count", before.length, 2000, "Returning to Rietveld restores all parameter rows");
            compare(describe(analysisRows(table)), before, "The restored Analysis identities retain their original free flags");
            compare(selectors(), beforeOptions, "Every datablock, category and parameter selector restores its Rietveld counts");
        }
    }

    function test_pawley_intensities_count_without_an_analysis_row() {
        openProject("tests/fixtures/powder_calculation/two_banks", {
            "alpha": "pawley",
            "beta": "pawley"
        });
        const table = analysisTable();
        const rows = analysisRows(table);
        verify(rows.length > 0 && rows.every(row => !/extracted_intensit|pawley intensit/i.test([row.fullName, row.uid, row.rowLabel].join(" "))),
               "Every Analysis row represents an ordinary parameter with no Pawley intensity row");
        verify(!selectorOptions(Ui.page(app), "category").some(text => /Pawley intensities/.test(text)),
               "The category selector has no grouped intensity entry");
        table.sourceModel.nameFilter = "extracted_intensities[";
        tryCompare(table, "count", 0, 2000, "The actual rendered table cannot find a Pawley intensity row by its former identity");
        const status = Ui.control(Probe, app, "statusBar.parameters");
        verify(status, "The actual status bar displays the independent fit totals");
        const ordinaryFree = rows.filter(row => row.fittable && row.free).length;
        const ordinaryFixed = rows.filter(row => row.fittable && !row.free).length;
        const intensities = 4;
        tryCompare(status, "valueText", `${ordinaryFree + ordinaryFixed} in this fit (${ordinaryFree} free, ${ordinaryFixed} fixed) + ${intensities} intensities`,
                   2000, "One orbit for each of two structures and two banks contributes four fitted intensities beside the ordinary counts despite the saved unmarked inputs");
    }

    function test_magnetic_drift_has_the_best_state_status() {
        const copy = openProject("docs/user/cli/pd-neut-cwl_cosio-d20_2k/project", {cosio: "le_bail"});
        const file = "experiments/d20.edi";
        const source = SettingsProof.text(copy, file);
        verify(source.includes("_instrument_profile.asym_fcj_sl 0()"), "The owner drift witness starts with the published FCJ input");
        verify(SettingsProof.write(copy, file, source.replace("_instrument_profile.asym_fcj_sl 0()", "_instrument_profile.asym_fcj_sl 0")),
               "The owner free set holds both FCJ apertures fixed");
        const analysis = "analysis/analysis.edi";
        verify(SettingsProof.write(copy, analysis, SettingsProof.text(copy, analysis) + "\n_minimizer.max_iterations 1000\n"),
               "The measured owner input retains the generous limit so it cannot manufacture an early stop");
        Session.closeProject();
        verify(Session.openProject(copy), "The app opens the disposable owner drift project");
        tryCompare(Session.project, "calculating", false, 10000, "The owner free set has reached the actual current pattern");
        page("analysis");
        Ui.click(test, Probe, app, "statusBar.fit.button");
        tryVerify(() => !Session.project.fit.running && Number(Session.project.fit.iterations) > 0,
                  15000, "The actual fit reaches its terminal state before reading the status");
        verify(Number(Session.project.fit.iterations) <= 50, "The magnetic fit stops within the owner's iteration bound");
        const outcome = Ui.control(Probe, app, "statusBar.fit.outcome");
        verify(outcome, "The fit outcome is visible in the actual status bar");
        const rule = /^(_fit_result\.stopping_rule[ \t]+)(\S+)/m;
        // Crysta ADR-0138 §7 records convergence for this held-asymmetry CoSiO input.
        tryCompare(outcome, "valueText", "Success", 2000, "The converged fit displays its successful outcome");
        const project = Session.project;
        tryVerify(() => project.readyForEdit(), 10000, "The converged result finishes publication before Save");
        const beforeSave = SettingsProof.text(copy, analysis);
        verify(!rule.test(beforeSave), "The authored analysis has no stopping rule before the fit is saved");
        let requested = false;
        tryVerify(() => {
            if (requested)
                return true;
            requested = Session.save();
            if (requested)
                return true;
            const refusal = Session.lastError;
            if (/while a fit is being finished|still being published/i.test(refusal))
                return false;
            verify(!refusal, "Saving the converged fit is refused: " + refusal);
            requested = true; // A deferred Save has no refusal and is checked on disk below.
            return true;
        }, 10000, "Save accepts the converged fit after its publication");
        let saved;
        tryVerify(() => {
            saved = SettingsProof.text(copy, analysis);
            return !!saved && saved !== beforeSave && !project.saving;
        }, 10000, "The ordinary Save writes the newly delivered fit to disk");
        compare(saved.match(rule)?.[2], "chi_square_change", "The held-asymmetry fit records its documented convergence rule");

        Session.closeProject();
        // The separate readback control authors the best-state record directly.
        verify(SettingsProof.write(copy, analysis, saved.replace(rule, "$1best_state")),
               "The disposable saved record exercises the distinct best-state stopping rule");
        verify(Session.openProject(copy), "The application opens the saved best-state control");
        page("analysis");
        const retained = Ui.control(Probe, app, "statusBar.fit.outcome");
        verify(retained, "The saved best-state outcome is visible in the actual status bar");
        tryCompare(retained, "valueText", "Best state kept", 2000,
                   "The application names the lower state when the saved stopping rule records a best state");
    }
}
