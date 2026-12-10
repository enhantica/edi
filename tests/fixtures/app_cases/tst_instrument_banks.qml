// SPDX-License-Identifier: BSD-3-Clause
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
        const expected = {27: -1, 58: 3, 90: 2, 121: 1, 152: 0};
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
        project.fit.reset();
        tryVerify(() => !project.calculating && project.fit.scanProcessed === 0, 60000);
        const expected = chosen.map((source, row) => data.undone || source < 0 ? before[row] : constants[source]);
        tryVerify(() => JSON.stringify(values()) === JSON.stringify(expected), 10000, "the next fit's start");
    }
}
