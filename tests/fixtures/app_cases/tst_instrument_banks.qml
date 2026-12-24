// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import QtTest

import edi.app

// One instrument file loaded into an experiment's banks (edi ADR-0135): matched by detector angle, shown before
// anything changes, all or none, and one Undo step. The file is made up: four banks numbered from the highest angle,
// each with its own d-to-time constant, and one zero for all; the experiment has a fifth bank at 27°.
TestCase {
    id: test

    name: "InstrumentBanks"
    when: windowShown

    readonly property url wish: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish/project")
    readonly property string file: ApplicationInfo.localPath(Qt.resolvedUrl("../instrument_banks/four_banks.irf"))
    readonly property var constants: [20500, 18500, 15000, 10300]

    function init() {
        verify(Session.openProject(wish), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
        // A copy: a loaded series writes its files into the project.
        const folder = StandardPaths.writableLocation(StandardPaths.TempLocation) + `/edi-instrument-banks-${Date.now()}`;
        verify(Session.saveAs(folder), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
        compare(blocks().length, 5);
    }
    function cleanup() {
        Session.closeProject();
    }
    function blocks() {
        return Session.project.instrumentBlocks(Session.project.currentExperimentGroup);
    }
    function parameter(block, name) {
        Session.project.currentExperimentIndex = block;
        tryCompare(Session.project, "currentExperimentIndex", block);
        return Session.project.currentExperiment.instrument.parameterNamed(name);
    }
    function values(name) {
        return blocks().map(block => parameter(block, name).value);
    }

    function test_banks_match_by_angle() {
        const before = values("calib_d_to_tof_linear");
        const plan = Session.project.planInstrumentLoad(file, blocks());
        verify(!plan.error, plan.error);
        verify(!plan.direct);
        const expected = {
            27: -1,
            58: 3,
            90: 2,
            121: 1,
            152: 0
        };
        for (const bank of plan.banks)
            compare(bank.source, expected[Math.floor(parseFloat(bank.angle))], bank.angle);
        compare(plan.banks.filter(bank => bank.source < 0).length, 1);
        verify(!plan.banks.some(bank => bank.unclear));
        compare(plan.notes.length, 1, "the zero the banks share is said");
        verify(plan.notes[0].indexOf("-20") >= 0, plan.notes[0]);
        compare(values("calib_d_to_tof_linear"), before, "nothing changes before the load");
    }
    function test_load_is_one_undo_step() {
        const held = blocks();
        const before = values("calib_d_to_tof_linear");
        const zeros = values("calib_d_to_tof_offset");
        const plan = Session.project.planInstrumentLoad(file, held);
        const chosen = held.map(block => plan.banks.find(bank => bank.block === block).source);
        const filled = held.filter((block, row) => chosen[row] >= 0);
        const names = chosen.filter(source => source >= 0).map(source => plan.sources[source].bank);
        verify(Session.project.loadInstrumentBanks(file, filled, names), Session.project.lastError);
        compare(values("calib_d_to_tof_linear"), chosen.map((source, row) => source < 0 ? before[row] : constants[source]));
        compare(values("calib_d_to_tof_offset"), zeros, "FullProf's shared zero is not taken");
        verify(Session.project.canUndo);
        Session.project.undo();
        tryVerify(() => !Session.project.calculating, 30000);
        compare(values("calib_d_to_tof_linear"), before);
        verify(!Session.project.canUndo, "one step for every bank");
    }
    function test_one_bank_takes_the_closest_angle() {
        const last = blocks().map(block => Session.project.planInstrumentLoad(file, [block]).banks[0]);
        const at27 = last.find(bank => bank.angle.startsWith("27"));
        compare(at27.source, 3, "however far it is");
    }
    function test_a_refused_bank_leaves_every_bank_unchanged() {
        const held = blocks();
        const before = values("calib_d_to_tof_linear");
        Session.project.planInstrumentLoad(file, held);
        verify(!Session.project.loadInstrumentBanks(file, held.slice(0, 2), ["1", "9"]));
        compare(values("calib_d_to_tof_linear"), before);
        verify(!Session.project.canUndo);
    }

    function test_a_series_is_named_by_its_experiment() {
        Session.closeProject();
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project")), Session.lastError);
        const project = Session.project;
        tryVerify(() => !project.calculating, 60000);
        verify(project.series);
        compare(project.seriesName, "wish");
        compare(project.experimentGroups.count, 1);
        compare(project.experimentGroups.text(0, "name"), "wish");
    }

    // A series with results: a run shows its fitted values, and the file goes to what the next fit starts from.
    function test_a_fitted_series_takes_the_file_data() {
        return [
            {
                tag: "loaded",
                undone: false
            },
            {
                tag: "undone",
                undone: true
            }
        ];
    }
    function test_a_fitted_series_takes_the_file(data: var) {
        Session.closeProject();
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project")), Session.lastError);
        const project = Session.project;
        tryVerify(() => !project.calculating, 60000);
        const held = project.instrumentBlocks(0);
        compare(held.length, 5);
        const shown = () => project.banks.text(0, "file");
        const values = () => held.map(block => {
                project.currentBank = [...held.keys()].find(bank => project.banks.text(bank, "block") === String(block));
                return project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear").value;
            });
        const before = values();
        const first = project.currentDatasetIndex;
        const file_before = shown();
        verify(file_before.indexOf("*") < 0 && file_before.endsWith(".xye"), file_before);
        project.fit.start();
        tryVerify(() => project.fit.scanProcessed >= 2, 120000);
        project.fit.cancel();
        tryVerify(() => !project.fit.running && !project.calculating, 60000);
        project.currentExperimentIndex = first === 0 ? 1 : 0;
        tryVerify(() => !project.calculating && shown() !== file_before, 60000);
        const plan = project.planInstrumentLoad(file, held);
        const chosen = held.map(block => plan.banks.find(bank => bank.block === block).source);
        const load = () => {
            project.planInstrumentLoad(file, held);
            return project.loadInstrumentBanks(file, held.filter((block, row) => chosen[row] >= 0), chosen.filter(source => source >= 0).map(source => plan.sources[source].bank));
        };
        verify(load(), project.lastError);
        project.currentExperimentIndex = first;
        tryVerify(() => !project.calculating && shown() === file_before, 60000);
        verify(project.canUndo);
        project.undo();
        tryVerify(() => !project.calculating, 60000);
        compare(shown(), file_before, "the chosen run stays shown");
        if (!data.undone)
            verify(load(), project.lastError);
        // Reset waits for the calculation the load started.
        tryVerify(() => !project.calculating, 60000);
        project.fit.reset();
        tryVerify(() => !project.calculating && project.fit.scanProcessed === 0, 60000);
        const expected = chosen.map((source, row) => data.undone || source < 0 ? before[row] : constants[source]);
        tryVerify(() => JSON.stringify(values()) === JSON.stringify(expected), 10000, "the next fit's start");
    }

    SignalSpy {
        id: previewed
        signalName: "seriesGroupsPreviewed"
    }
    SignalSpy {
        id: settled
        signalName: "dataLoadSettled"
    }
    SignalSpy {
        id: informed
        signalName: "information"
    }
    function series_files(banks, folder = "series") {
        const files = [];
        for (const run of [1001, 1002])
            for (const bank of banks)
                files.push(Qt.resolvedUrl(`../instrument_banks/${folder}/${run}-${bank}.gss`));
        return files;
    }
    // A series' files go to the banks by detector angle: 1 to 5 are the experiment's, 6 is at 40 degrees.
    function test_a_series_goes_to_the_banks_by_angle() {
        const project = Session.project;
        for (const spy of [previewed, settled, informed]) {
            spy.target = project;
            spy.clear();
        }
        const files = series_files([1, 2, 3, 4, 5, 6]);
        const before = values("calib_d_to_tof_linear");
        const request = project.previewSeriesGroups(files);
        tryVerify(() => previewed.signalArguments.some(args => args[0] === request), 10000);
        const preview = previewed.signalArguments.find(args => args[0] === request);
        verify(preview[2], preview[1]);
        verify(preview[1].indexOf("2 points, 5 experiments") >= 0, preview[1]);
        verify(preview[1].indexOf("*-6.gss (40") >= 0, preview[1]);
        verify(project.loadSeriesOfJointFits(project.currentExperiment, files, true), project.lastError);
        tryVerify(() => settled.count === 1, 60000);
        verify(settled.signalArguments[0][1], project.lastError);
        tryVerify(() => !project.calculating, 30000);
        verify(project.series);
        verify(informed.signalArguments.some(args => args[0].indexOf("*-6.gss (40") >= 0), "the files of no bank are named");
        const own = {
            27: 1,
            58: 2,
            90: 3,
            121: 4,
            152: 5
        };
        for (let bank = 0; bank < 5; ++bank)
            compare(project.banks.text(bank, "file"), `1001-${own[Math.floor(parseFloat(project.banks.text(bank, "angle")))]}.xye`);
        project.currentExperimentIndex = 1;
        tryVerify(() => project.banks.text(0, "file").startsWith("1002-"), 30000);
        const held = [0, 1, 2, 3, 4].map(bank => {
            project.currentBank = bank;
            return project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear").value;
        });
        compare(held.sort((a, b) => a - b), before.sort((a, b) => a - b), "each bank keeps its calibration");
        // The files replaced measured data, which an Undo does not bring back (edi ADR-0149).
        verify(!project.canUndo, "a load over measured data is not undone");
    }
    function test_a_series_without_a_banks_files_is_refused() {
        const project = Session.project;
        previewed.target = project;
        previewed.clear();
        project.previewSeriesGroups(series_files([1, 2, 3, 4]));
        tryCompare(previewed, "count", 1, 10000);
        verify(!previewed.signalArguments[0][2]);
        verify(previewed.signalArguments[0][1].indexOf("no file states the detector angle") >= 0, previewed.signalArguments[0][1]);
    }

    SignalSpy {
        id: refused
        signalName: "refused"
    }
    // The series of a project never saved can be fitted: its results folder is made then.
    function test_a_series_never_saved_fits() {
        const project = Session.project;
        settled.target = project;
        settled.clear();
        verify(project.loadSeriesOfJointFits(project.currentExperiment, series_files([1, 2, 3, 4, 5]), true), project.lastError);
        tryVerify(() => settled.count === 1, 60000);
        tryVerify(() => !project.calculating, 30000);
        refused.target = project.fit;
        refused.clear();
        project.fit.start();
        compare(refused.signalArguments.map(args => args[0]), []);
        verify(project.fit.running);
        project.fit.cancel();
        tryVerify(() => !project.fit.running, 60000);
    }

    // Each bank's scale, as files of another intensity unit need it: the data of these are 1000 times less (a
    // project from FullProf holds its ISIS intensities per ms, the files are per microsecond), or of the same order.
    function test_scales_follow_the_intensity_unit_data() {
        return [
            {
                "tag": "per microsecond",
                "folder": "series_per_us",
                "factor": 1000
            },
            {
                "tag": "same unit",
                "folder": "series",
                "factor": 1
            }
        ];
    }
    function test_scales_follow_the_intensity_unit(data) {
        const project = Session.project;
        const read = () => [0, 1, 2, 3, 4].map(bank => {
                project.currentBank = bank;
                const experiment = project.currentExperiment;
                return [experiment.name, experiment.linkedStructures.item(0, "scale").value, experiment.background.item(0, "intensity").value];
            });
        const before = read();
        settled.target = project;
        settled.clear();
        verify(project.loadSeriesOfJointFits(project.currentExperiment, series_files([1, 2, 3, 4, 5], data.folder), true), project.lastError);
        tryVerify(() => settled.count === 1, 60000);
        tryVerify(() => !project.calculating, 30000);
        verify(project.series);
        const after = read();
        for (let bank = 0; bank < 5; ++bank) {
            project.currentBank = bank;
            verify(project.currentExperiment.pattern.count > 0, "The rebinned data still load into each bank");
            verify([before[bank][0], after[bank][0]].every(name => typeof name === "string" && name.length > 0),
                "Both snapshots identify the detector bank by its defined, nonempty name");
            compare(after[bank][0], before[bank][0], "The incoming file reaches its matched detector bank");
            for (const value of [1, 2])
                fuzzyCompare(after[bank][value] * data.factor, before[bank][value], Math.abs(before[bank][value]) * 1e-9,
                    "Each phase scale and manual background follows the unit inferred from the overlapping intensities");
        }
    }
}
