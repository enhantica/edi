// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/MeasuredLoad.js" as MeasuredLoad

TestCase {
    id: test
    name: "LinkedNexusAxis"
    when: windowShown
    property var app
    property url location
    property bool oldAsk

    Component {
        id: application
        Main { width: 1440; height: 900; visible: true }
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        Preferences.askDataLoadOptions = oldAsk;
    }

    function open(tof) {
        oldAsk = Preferences.askDataLoadOptions;
        Preferences.askDataLoadOptions = true;
        const template = tof ? ExampleRoots.fixed("pd-neut-tof_cecoal-polaris/project") :
                               "tests/fixtures/table_display";
        location = SettingsProof.copyProject(Probe.repoUrl(template));
        verify(Session.openProject(location), "The private project opens with established experiment calibration");
        app = application.createObject(null);
        verify(app !== null, "The data-load settings belong to the real application");
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted &&
                  !Session.project.calculating && Probe.datasetReady(Session.project),
                  10000, "The original experiment is ready before changing its measured data");
    }

    function observationAxis() {
        return Probe.rows(Session.project.currentExperiment.pattern).map(row => row.x);
    }

    function click(item) {
        verify(item !== null && item.visible && item.enabled && item.width > 0 && item.height > 0,
               "The visible data-load control accepts pointer input");
        mouseClick(item, item.width / 2, item.height / 2);
    }

    function load(source, copy) {
        const project = Session.project;
        const file = Probe.repoUrl("tests/fixtures/online_links/" + source + ".h5");
        const before = project.startedDataLoad();
        verify(!project.loadDataInto(project.currentExperiment, file),
               "Replacing the single NeXus file waits for confirmation (ADR-0149)");
        compare(project.startedDataLoad(), before, "The replacement question precedes any numbered load");
        MeasuredLoad.answerOneWay(test, Ui.experimentDialog(test, app, "datasets.replaceData"), true);
        tryVerify(() => project.startedDataLoad() > 0 && project.startedDataLoad() !== before, 6000,
                  "Confirming the replacement starts the single NeXus measured-data load");
        const dialog = findChild(app, "dataLoad.options");
        tryVerify(() => dialog !== null && dialog.opened, 6000, "The measured-data dialog displays its storage choice");
        const box = findChild(dialog.contentItem, "dataLoad.copy");
        if (box !== null && box.visible && box.enabled) {
            if (box.checked !== copy)
                click(box);
            compare(box.checked, copy, "The load takes the requested copy or link choice");
            click(dialog.standardButton(Dialog.Ok));
        } else {
            verify(!copy, "A loaded copy must be offered by the ordinary dialog");
            project.applyDataLoad([], false, false, false, false);
        }
    }

    function test_missing_file_calibration_refuses_link_data() {
        return [
            {tag: "reciprocal-q", tof: false, name: "q_without_wavelength"},
            {tag: "d-spacing", tof: true, name: "tof_d_without_calibration"}
        ];
    }

    function test_missing_file_calibration_refuses_link(data) {
        open(data.tof);
        const before = observationAxis();
        verify(before.length > 2, "The original measured project provides a distinct populated axis");
        load(data.name, false);
        const error = findChild(app, "refusal.dialog");
        tryVerify(() => error !== null && error.opened, 6000, "The refused link shows its reason to the user");
        verify(/(?:wavelength|calibration)/i.test(error.message) && /copy.*data.*project/i.test(error.message),
               "The message names the missing calibration and advises copying the data: " + error.message);
        compare(observationAxis(), before, "The refused load preserves the original measured observations");
    }

    function test_reopen_preserves_first_loaded_axis_data() {
        return [
            {tag: "linked-cw-q", tof: false, name: "q_nm", linked: true, points: 2, q: [2, 3.5]},
            {tag: "linked-cw-d", tof: false, name: "cw_calibrated_d", linked: true, points: 2, d: [2, 2.5]},
            {tag: "linked-tof-q", tof: true, name: "tof_calibrated_q", linked: true, points: 2, q: [2, 3.5]},
            {tag: "linked-tof-d", tof: true, name: "tof_calibrated_d", linked: true, points: 2, d: [2, 2.5]},
            {tag: "linked-two-theta", tof: false, name: "centres", linked: true, points: 2},
            {tag: "linked-tof", tof: true, name: "tof_bank", linked: true, points: 2},
            {tag: "copied-q", tof: false, name: "q_without_wavelength", linked: false, points: 2},
            {tag: "copied-d", tof: true, name: "tof_d_without_calibration", linked: false, points: 3}
        ];
    }

    function test_reopen_preserves_first_loaded_axis(data) {
        open(data.tof);
        load(data.name, !data.linked);
        const project = Session.project;
        tryVerify(() => !project.loadingData && !project.calculating && Probe.datasetReady(project) &&
                  observationAxis().length === data.points, 10000, "The first load publishes the exact authored point count");
        const first = observationAxis();
        verify(first.every(Number.isFinite), "The first read publishes finite observation positions");
        if (data.q || data.d) {
            const spacing = data.q ? data.q.map(q => 2 * Math.PI / q) : data.d;
            const expected = spacing.map(d => data.tof ? 7476.91 * d - 1.54 * d * d - 9.29 :
                    360 / Math.PI * Math.asin(1.5406 / (2 * d))).sort((a, b) => a - b);
            for (let index = 0; index < expected.length; ++index)
                verify(Math.abs(first[index] - expected[index]) < 1e-8,
                       "The first read uses Bragg geometry or the file TOF calibration at point " + index);
        }
        const field = data.tof ? "calib_d_to_tof_linear" : "setup_wavelength";
        const calibration = project.currentExperiment.instrument.parameterNamed(field);
        verify(calibration !== null && calibration.value > 0, "The loaded experiment has the calibration to change");
        // The project writes calibrations without an s.u. at six significant digits.
        const changed = Number((calibration.value * 1.001).toPrecision(6));
        verify(changed !== calibration.value, "The six-digit calibration edit differs from the original");
        calibration.value = changed;
        tryCompare(calibration, "value", changed, 2500, "The experiment changes its calibration before the save");
        const model = "experiments/" + project.currentExperiment.name + ".edi";
        tryVerify(() => !project.calculating && project.readyForEdit(), 10000,
                  "The calibration edit settles before ordinary Save (ADR-0149)");
        compare(calibration.value, changed, "The settled calculation retains the edited calibration");
        verify(Session.save(), "The real project save accepts the chosen storage mode: " + Session.lastError);
        const text = SettingsProof.text(location, model);
        verify(text.length > 0, "The saved experiment document is readable");
        compare(text.includes("_data_source.path"), data.linked,
                "The saved model retains the chosen link or copied observations");

        Session.closeProject();
        verify(Session.openProject(location), "The saved calibrated project reopens");
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project) &&
                  observationAxis().length === data.points, 10000,
                  "The reopened project publishes its NeXus observation positions");
        const reopened = Session.project.currentExperiment.instrument.parameterNamed(field);
        verify(reopened !== null && reopened.value === changed,
               "The reader restores the exact six-digit calibration from disk");
        compare(observationAxis(), first, "A different saved calibration cannot move the first loaded x values");
    }
}
