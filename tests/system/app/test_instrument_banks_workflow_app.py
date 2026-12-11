# SPDX-License-Identifier: BSD-3-Clause
"""Instrument loading and file labels through the App's banked series workflow."""

import ctypes
import json
import os
import struct
import sys
from pathlib import Path

import edi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native
from tests.system.app.test_calibration_transitions_app import run_app

ROOT = Path(__file__).resolve().parents[3]
BANKS = ('wish_low', 'wish_mid', 'wish_high')
ANGLES = (27.5, 121.5, 152.8)
TEMPLATE = (10010, 12020, 14040)
PROCESSED = (11111, 13222, 15333)
FILE_VALUES = (10010, 18500, 20500)
TEMPLATE_WIDTHS = (11, 12, 13)
PROCESSED_WIDTHS = (31, 32, 33)
FILE_WIDTHS = (11, 25, 20)
LOADED = ('', 'authored.irf', 'authored.irf')
RUNS = ('run0', 'run1', 'run2')

SERIES_QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "InstrumentBanksSeries"

    function init() {
        verify(Session.openProject(Probe.referenceUrl("before")), Session.lastError);
        tryVerify(() => Session.project.series && Session.project.banks.count === 3,
                  5000, "The authored WISH-style series has three detector banks");
    }
    function cleanup() { Session.closeProject(); }

    function selectRun(point) {
        const project = Session.project;
        project.currentExperimentIndex = point;
        tryVerify(() => project.currentExperimentIndex === point && Probe.datasetReady(project)
                        && !project.calculating && bankRows().every((row, bank) => {
                            const model = project.banks.item(row, "experiment");
                            return model?.measuredRange.minimum === 7000 + 80 * bank + 13 * point
                                && model.measuredRange.points === 24;
                        }),
                  5000, "The requested run and its observations have settled");
    }
    function bankRows() {
        const banks = Session.project.banks;
        const labels = Array.from({length: banks.count}, (_, bank) => banks.text(bank, "name"));
        return ["wish_low", "wish_mid", "wish_high"].map(name => labels.indexOf(name));
    }
    function bankStates() {
        const project = Session.project;
        return bankRows().map(bank => {
            const experiment = project.banks.item(bank, "experiment");
            const term = experiment.instrument.parameterNamed("calib_d_to_tof_linear");
            const width = experiment.peak.parameterNamed("broad_gauss_sigma_2");
            return [term.value, experiment.instrumentFile, width.free, width.value];
        });
    }

    function loadBanks() {
        const project = Session.project;
        const path = ApplicationInfo.localPath(Probe.referenceUrl("authored.irf"));
        const blocks = Array.from(project.instrumentBlocks(project.currentExperimentGroup));
        const plan = project.planInstrumentLoad(path, blocks);
        verify(!plan.error, plan.error);
        const banks = ["wish_low", "wish_mid", "wish_high"].map(
            name => plan.banks.find(bank => bank.name === name));
        compare(banks.map(bank => bank.source), [-1, 1, 0],
                "The authored angles match two source banks and omit the low bank");
        const selected = banks.slice(1).map(bank => bank.block);
        verify(project.loadInstrumentBanks(path, selected, ["2", "1"]), project.lastError);
        tryCompare(project, "calculating", false, 5000);
    }

    function check_load() {
        verify(Session.project.fit.scanFitted === 1, "The fixture holds one completed fit result");
        selectRun(1);
        const initial = bankStates();
        loadBanks();
        const shown = bankStates();
        selectRun(2);
        const nextRun = bankStates();
        verify(Session.saveAs(Probe.referenceUrl("loaded")), Session.lastError);
        Session.closeProject();
        verify(Session.openProject(Probe.referenceUrl("loaded")), Session.lastError);
        selectRun(2);
        const reopened = bankStates();
        Session.closeProject();

        verify(Session.openProject(Probe.referenceUrl("before")), Session.lastError);
        selectRun(1);
        loadBanks();
        selectRun(2);
        const project = Session.project;
        verify(project.canUndo, "The whole instrument load has one undo step");
        project.undo();
        tryCompare(project, "calculating", false, 5000);
        verify(!project.canUndo, "Undo consumes the one instrument load command");
        selectRun(0);
        const undone = bankStates();
        verify(Session.saveAs(Probe.referenceUrl("undone")), Session.lastError);
        verify(Probe.appendNotes(Probe.referenceUrl("actual.json"), JSON.stringify({
                   initial, shown, nextRun, undone, reopened})), "Record every state transition");
    }

    function check_file_names() {
        const files = [];
        for (const point of [0, 2, 1]) {
            selectRun(point);
            const banks = Session.project.banks;
            files.push(bankRows().map(bank => banks.text(bank, "file")));
        }
        verify(Probe.appendNotes(Probe.referenceUrl("actual.json"), JSON.stringify(files)),
               "Record the Data file column for three selected runs");
    }
    function test_workflow() { check_WORKFLOW(); }
}
"""

CHOOSER_QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

Item {
    id: scene
    width: 900
    height: 650
    TestCase {
        name: "InstrumentFileChooser"
        when: windowShown
        function test_single_block() {
            verify(Session.openProject(Probe.referenceUrl("before")), Session.lastError);
            const project = Session.project;
            tryCompare(project, "calculating", false, 5000);
            const component = Qt.createComponent(SOURCE);
            compare(component.status, Component.Ready, component.errorString());
            const group = component.createObject(scene, { project, width: 850, pageShown: true });
            verify(group !== null, "The real Experiments group owns the file chooser route");
            const path = ApplicationInfo.localPath(Probe.referenceUrl("authored.irf"));
            const blocks = project.instrumentBlocks(project.currentExperimentGroup);
            group.openInstrumentFile(project.currentExperiment, blocks, path);
            tryCompare(project.currentExperiment, "instrumentFile", "authored.irf", 5000);
            const width = project.currentExperiment.peak.parameterNamed("broad_gauss_w");
            verify(width !== null && !width.free, "The loaded Gaussian width must start fixed");
            tryCompare(project, "calculating", false, 5000);
            verify(Session.saveAs(Probe.referenceUrl("loaded")), Session.lastError);
            group.destroy();
            Session.closeProject();
        }
    }
}
"""


def observations(bank, run):
    axis = [7000 + 80 * bank + 13 * run + 100 * point for point in range(24)]
    counts = [100 + 50 * bank + 17 * run + point for point in range(len(axis))]
    return axis, counts, [2] * len(axis)


def stage_series_results(before):
    analysis = before / 'analysis/analysis.edi'
    analysis.write_text(
        '_edi.schema_version 3\n_fitting_mode.type sequential\n'
        '_sequential_fit.data_dir data\n'
        'loop_\n_sequential_fit_experiment.experiment_id\n'
        '_sequential_fit_experiment.file_pattern\n'
        + ''.join(f'{name} "*_{name}.xye"\n' for name in BANKS)
    )
    (analysis.parent / 'results.csv').write_text(
        'point,fit_result.success,fit_result.reduced_chi_square,fit_result.iterations\n'
        'run1,True,1.25,3\n'
    )
    data = before / 'data'
    data.mkdir()
    for ordinal, name in enumerate(BANKS):
        for index, run in enumerate(RUNS):
            rows = zip(*observations(ordinal, index), strict=True)
            (data / f'{run}_{name}.xye').write_text(
                'XYDATA\n' + ''.join(f'{x} {y} {su}\n' for x, y, su in rows)
            )
    term = 'instrument.d_to_tof_linear'
    width = 'instrument_profile.broad_gauss_sigma_2'
    header = (
        'point,experiment,file_path,file_size,file_modified,fit_result.chi_square,'
        f'fit_result.n_data_points,{term},{term}.uncertainty,{width},{width}.uncertainty\n'
    )
    recorded = []
    for ordinal, (name, value) in enumerate(zip(BANKS, PROCESSED, strict=True)):
        file = data / f'run1_{name}.xye'
        points = len(observations(ordinal, 1)[0])
        recorded.append(
            f'run1,{name},data/{file.name},{file.stat().st_size},'
            f'{file.stat().st_mtime_ns},30,{points},{value},0.25,{PROCESSED_WIDTHS[ordinal]},0.5\n'
        )
    (analysis.parent / 'results_experiments.csv').write_text(header + ''.join(recorded))


def stage_series(root):
    project = edi.Project(name='Authored WISH-style series')
    project.experiments.clear()
    project.structures.clear()
    project.structures.add_from_cif_str(native.PHASE)
    for ordinal, (name, angle, difc) in enumerate(zip(BANKS, ANGLES, TEMPLATE, strict=True)):
        fields = native.TOF_LAW | {
            native.DIFC: difc,
            '_instrument.setup_twotheta_bank': angle,
            '_instrument_profile.broad_gauss_sigma_2': TEMPLATE_WIDTHS[ordinal],
        }
        bank = edi.ExperimentFactory.from_cif_str(native.cif_text(fields, {}))
        bank.name = name
        project.experiments.add(bank)
        bank.linked_structures.create(structure_id='phase', scale=1)
        axis, counts, sigma = observations(ordinal, 0)
        bank.data = edi.PdTofData(
            time_of_flight=axis, intensity_meas=counts, intensity_meas_su=sigma
        )
    before = root / 'before'
    project.save_as(before)
    stage_series_results(before)
    authored = ROOT / 'tests/fixtures/instrument_banks/four_banks.irf'
    (root / 'authored.irf').write_text(authored.read_text())
    (root / 'actual.json').touch()
    return before


def run_series(root, case):
    before = stage_series(root)
    original = native.disk_snapshot(before), (root / 'authored.irf').read_bytes()
    run_app(root, SERIES_QML.replace('WORKFLOW', case), case)
    assert (native.disk_snapshot(before), (root / 'authored.irf').read_bytes()) == original, (
        'The workflow must preserve the authored series project and instrument source'
    )
    return json.loads((root / 'actual.json').read_text())


def assert_template(root, difc, widths, files):
    project = edi.Project.load(root)
    for ordinal, (bank, expected, file) in enumerate(zip(BANKS, difc, files, strict=True)):
        experiment = project.experiments[bank]
        assert experiment.instrument.calib_d_to_tof_linear.value == expected, (
            f'{bank} must save its intended template calibration at {root.name}'
        )
        assert experiment.instrument_profile.broad_gauss_sigma_2.value == widths[ordinal], (
            f'{bank} must save its intended template width at {root.name}'
        )
        assert experiment.instrument_file == (file or None), (
            f'{bank} must save its intended instrument provenance at {root.name}'
        )
        if file:
            assert not experiment.instrument_profile.broad_gauss_sigma_2.free, (
                f'{bank} must reopen with the imported width fixed at {root.name}'
            )
        assert tuple(
            map(
                list,
                (
                    experiment.data.time_of_flight,
                    experiment.data.intensity_meas,
                    experiment.data.intensity_meas_su,
                ),
            )
        ) == observations(ordinal, 0), (
            f'{bank} must retain its template observations when another run is displayed'
        )


def test_processed_wish_series_load_reaches_the_template(tmp_path):
    result = run_series(tmp_path, 'load')
    assert tuple(row[0] for row in result['initial']) == PROCESSED, (
        'The processed run must display values distinct from both the template and the IRF'
    )
    assert tuple(row[3] for row in result['initial']) == PROCESSED_WIDTHS, (
        'The processed run must display widths distinct from both the template and the IRF'
    )
    assert tuple(row[0] for row in result['shown']) == (PROCESSED[0], *FILE_VALUES[1:]), (
        'The shown run must load only the banks matched by detector angle'
    )
    assert tuple(row[3] for row in result['shown']) == (PROCESSED_WIDTHS[0], *FILE_WIDTHS[1:]), (
        'The shown run must change only the widths of the matched banks'
    )
    for state in ('nextRun', 'reopened'):
        assert tuple(row[0] for row in result[state]) == FILE_VALUES, (
            f'The new calibrations and the omitted bank template must be present in {state}'
        )
        assert tuple(row[3] for row in result[state]) == FILE_WIDTHS, (
            f'The new widths and the omitted bank template must be present in {state}'
        )
        assert tuple(row[1] for row in result[state]) == LOADED, (
            f'File provenance must follow the loaded banks in {state}'
        )
        assert result[state][0][2] == result['initial'][0][2] and all(
            not row[2] for row in result[state][1:]
        ), f'Imported widths stay fixed and the omitted bank keeps its Free flag in {state}'
    assert tuple(row[0] for row in result['undone']) == TEMPLATE, (
        'One undo must restore the original template calibration for every bank'
    )
    assert tuple(row[3] for row in result['undone']) == TEMPLATE_WIDTHS, (
        'One undo must restore the original template widths for every bank'
    )
    assert_template(tmp_path / 'loaded', FILE_VALUES, FILE_WIDTHS, LOADED)
    assert_template(tmp_path / 'undone', TEMPLATE, TEMPLATE_WIDTHS, ('', '', ''))


def test_data_file_column_follows_the_selected_series_run(tmp_path):
    actual = run_series(tmp_path, 'file_names')
    expected = [[f'{run}_{bank}.xye' for bank in BANKS] for run in ('run0', 'run2', 'run1')]
    assert actual == expected, (
        'The Data file column must identify the exact input of every bank for the selected run'
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='Uses the Linux kernel file-open observer')
def test_single_block_irf_chooser_reads_the_file_once(tmp_path):
    source = proof.write_cw_irf(tmp_path / 'authored.irf', replacement=True)
    original = source.read_bytes()
    native.make_project(native.cif_text(native.CW_LAW, {}), tof=False).save_as(tmp_path / 'before')
    group = Path(
        os.environ.get(
            'EDI_APP_EXPERIMENT_GROUP_QML', ROOT / 'app/qml/Pages/Experiment/ExperimentsGroup.qml'
        )
    )
    qml = CHOOSER_QML.replace('SOURCE', json.dumps(group.as_uri()))
    kernel = ctypes.CDLL(None, use_errno=True)
    kernel.inotify_add_watch.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_uint32]
    opened, closed_after_read = 0x20, 0x10  # linux/inotify.h IN_OPEN and IN_CLOSE_NOWRITE
    watcher = kernel.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
    assert watcher >= 0, 'The kernel observer must be available before starting the App'
    try:
        handle = kernel.inotify_add_watch(watcher, os.fsencode(source), opened | closed_after_read)
        assert handle >= 0, 'The read observer must watch the actual instrument source inode'
        run_app(tmp_path, qml, 'single_block')
        events = [entry[1] for entry in struct.iter_unpack('iIII', os.read(watcher, 4096))]
    finally:
        os.close(watcher)
    assert source.read_bytes() == original, 'The one-block source must survive unchanged'
    proof.assert_replacement_instrument(edi.Project.load(tmp_path / 'loaded').experiment, source)
    assert events == [opened, closed_after_read], (
        f'The one-block chooser must consume the planned IRF with one open and close: {events}'
    )
