"""Actual worker/view-model contracts; reference values come from the driver and disk."""

from __future__ import annotations

import copy
import csv
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
from pathlib import Path

import numpy as np
import pytest

from tests.conftest import (
    _build_native_observer,  # noqa: PLC2701 - shared native input observer
    corpus_case_dir,
)
from tests.fixtures.project_output import command_publication
from tests.fixtures.project_transactions.collection import example_environment
from tests.fixtures.scan_app.harness import (
    FULL,
    ROOT,
    SMALL,
    Harness,
    columns_hash,
    copy_project,
    csv_text,
    files,
    measured,
    measured_hash,
    projection_csv,
    read_csv,
    scale_project,
    template_measured,
)

MODES = ('sequential', 'independent')
BUNDLED_SCAN = 'pd-neut-cwl_cosio-d20_scan-213f'
# Free flags and names in scan_template/project and the full cooling-scan input.
SCAN_FREE_PARAMETER_NAMES = {
    *(f'cosio.cell.length_{axis}' for axis in 'abc'),
    'cosio.atom_site.Co1.adp_iso',
    *(f'cosio.atom_site.Co2.fract_{axis}' for axis in 'xz'),
    *(
        f'cosio.atom_site.{site}.{field}'
        for site in ('Si', 'O1', 'O2')
        for field in ('fract_x', 'fract_z', 'adp_iso')
    ),
    *(f'cosio.atom_site.O3.{field}' for field in ('fract_x', 'fract_y', 'fract_z', 'adp_iso')),
    *(
        f'd20.instrument_profile.{field}'
        for field in ('broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w', 'broad_lorentz_y')
    ),
    'd20.instrument.calib_twotheta_offset',
    'd20.linked_structure.cosio.scale',
    *(f'd20.background.{index}.intensity' for index in range(1, 15)),
}
DATASETS = range(162)  # Packet: run 01 of the frozen 324-file source, exactly 162 files.


def assert_cell_row(actual, expected):
    assert actual == expected, (
        'Scan run, consistency: every CSV cell equals the independent driver output'
    )


def assert_work(actual, expected, stage, common_hash=None):
    relevant = [row[1:] for row in actual if row[0] == stage]
    assert relevant == [[file.name, common_hash or measured_hash(file)] for file in expected], (
        'Stop and continue / scan run: optimizer entries identify exactly the intended '
        'files and full measured columns'
    )


@pytest.fixture(scope='module')
def scan_app_harness(tmp_path_factory):
    root = tmp_path_factory.mktemp('scan-app-execution')
    library, preload = _build_native_observer(root)
    return Harness(root, library, preload)


command_fault = command_publication.command_fault


@pytest.mark.parametrize('operation', ['reset', 'undo-reset', 'restore-run'])
def test_scan_result_publication_holds_the_project_lock(
    tmp_path, scan_app_harness, command_fault, monkeypatch, operation
):
    project = copy_project(SMALL, tmp_path / 'project')
    analysis = project / 'analysis'
    results = analysis / 'results.csv'
    record = analysis / 'scan-run.json'
    rows = 'file_path,rwp\n./experiments/d20_scan/observation.dat,1.25\n'
    earlier_run = json.dumps({
        'template': 'earlier',
        'last': 'scan',
        'seconds': 2,
        'outcome': 'success',
    })
    results.write_text(rows)
    record.write_text(
        json.dumps({'template': 'later', 'last': 'scan', 'seconds': 7, 'outcome': 'success'})
    )
    if operation == 'restore-run':
        kept = analysis / '.edi-set-aside/earlier-run'
        kept.mkdir(parents=True)
        (kept / record.name).write_text(earlier_run)
    receipt = tmp_path / 'receipt'
    direction = 'FROM' if operation == 'reset' else 'TO'
    for key, value in command_fault.items():
        monkeypatch.setenv(key, value)
    monkeypatch.setenv('EDI_COMMAND_PUBLICATION_RECEIPT', str(receipt))
    monkeypatch.setenv(
        'EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_FILE',
        str(command_publication.project_lock_file(project)),
    )
    monkeypatch.setenv(
        f'EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_{direction}',
        str(record if operation == 'restore-run' else results),
    )
    result = scan_app_harness.invoke('scan-result-publication', project, operation, deadline=15)
    assert result['reached'] and not result['error'], (
        'The app result route must complete its real move across the project boundary'
    )
    assert result['results'] == ('' if operation == 'reset' else rows), (
        'Reset must remove the public results, and Undo must restore the whole saved result set'
    )
    if operation == 'restore-run':
        assert result['run'] == earlier_run, 'The app must restore the earlier complete run record'
    assert receipt.is_file() and receipt.read_text() == 'result move holds the project lock\n', (
        'The actual scan result move must hold the same lock as folder Save and calc'
    )


# Each fixture below runs the app for one group of checks, so no test waits for the others' scans.
def full_run(harness, mode):
    """The 162-file scan by the independent driver and by the app's worker."""
    root = harness.scratch
    source = copy_project(FULL, root / (mode + '-reference'), mode)
    reference = harness.python_reference(source)
    rows = read_csv(reference.get('csv', ''))
    assert len(rows) == 162, (
        'Scan run, consistency: the independent driver must fit the full 162-file source'
    )
    target = copy_project(FULL, root / (mode + '-app'), mode)
    app = harness.invoke('run', target, observe=True)
    return {'reference': rows, 'app': app, 'files': files(source)}


@pytest.fixture(scope='module')
def sequential_run(scan_app_harness):
    return full_run(scan_app_harness, 'sequential')


@pytest.fixture(scope='module')
def independent_run(scan_app_harness):
    return full_run(scan_app_harness, 'independent')


@pytest.fixture
def mode_run(request, mode):
    return request.getfixturevalue(mode + '_run')


@pytest.fixture(scope='module')
def projection_execution(scan_app_harness, sequential_run):
    harness, root, observed = scan_app_harness, scan_app_harness.scratch, {}
    projection = copy_project(FULL, root / 'projection')
    csv_rows = sequential_run['reference']
    (projection / 'analysis/results.csv').write_text(csv_text(csv_rows))
    names = files(projection)
    analysis = projection / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text() + '\n_sequential_fit.template_file ' + names[17].name + '\n'
    )
    cells = root / 'projection-cells.json'
    cells.write_text(json.dumps(csv_rows))
    observed['inventory'] = harness.invoke('inventory', projection)
    observed['projectionReference'] = harness.invoke('reference-projection', projection, cells)
    observed['evolution'] = harness.invoke('evolution', projection)
    observed['click'] = harness.invoke('click', projection)
    observed['projectionRows'], observed['projectionFiles'] = csv_rows, names
    declaration = analysis.read_text().split('_sequential_fit_extract.id\n', 1)[1]
    extract_lines = declaration.split('\n\n', 1)[0].splitlines()
    fields = ['id'] + [line.rsplit('.', 1)[1] for line in extract_lines if line.startswith('_')]
    first_rule = dict(
        zip(
            fields,
            next(line for line in extract_lines if not line.startswith('_')).split(),
            strict=True,
        )
    )
    observed['extractNames'] = (first_rule['target'], first_rule['id'])
    return observed


@pytest.fixture(scope='module')
def index_evolution(scan_app_harness):
    fallback = copy_project(SMALL, scan_app_harness.scratch / 'index-axis')
    analysis = fallback / 'analysis/analysis.edi'
    analysis.write_text(analysis.read_text().split('\nloop_\n_sequential_fit_extract.id')[0])
    projection_csv(fallback, 3)
    rows = read_csv((fallback / 'analysis/results.csv').read_text())
    for row, path in zip(rows, files(fallback), strict=True):
        row['file_path'] = path.name
        del row['temperature']
    (fallback / 'analysis/results.csv').write_text(csv_text(rows))
    return scan_app_harness.invoke('evolution', fallback)


def full_flow(harness, mode, run):
    """Stop, Undo, Continue, an edit, Refit and Reset on one 162-file scan."""
    root = harness.scratch
    target = copy_project(FULL, root / (mode + '-flow'), mode, iterations=1)
    (target / 'analysis/results.csv').write_text(csv_text(run['reference']))
    (target / 'analysis/results-provenance.csv').write_text(
        'file_path,template\n' + files(target)[0].name + ',reset-undo-witness\n'
    )
    (target / 'analysis/scan-run.json').write_text(
        json.dumps({
            'template': 'reset-undo-witness',
            'seconds': 1.375,
            'outcome': 'maxIterations',
            'last': 'scan',
        })
    )
    expected_data = root / (mode + '-measured.json')
    expected_data.write_text(
        json.dumps({
            '_template': columns_hash(template_measured(target / 'experiments/d20.edi')),
            **{path.name: measured_hash(path) for path in files(target)},
        })
    )
    return harness.invoke('flow', target, expected_data, observe=True)


@pytest.fixture(scope='module')
def sequential_flow(scan_app_harness, sequential_run):
    return full_flow(scan_app_harness, 'sequential', sequential_run)


@pytest.fixture(scope='module')
def independent_flow(scan_app_harness, independent_run):
    return full_flow(scan_app_harness, 'independent', independent_run)


@pytest.fixture
def mode_flow(request, mode):
    return request.getfixturevalue(mode + '_flow')


@pytest.fixture(scope='module')
def unfitted_execution(scan_app_harness):
    harness, root = scan_app_harness, scan_app_harness.scratch
    unfitted = copy_project(FULL, root / 'unfitted')
    cells = root / 'unfitted-cells.json'
    cells.write_text(json.dumps([{'file_path': path.name} for path in files(unfitted)]))
    return {
        'unfitted': harness.invoke('inventory', unfitted),
        'unfittedReference': harness.invoke('reference-projection', unfitted, cells),
    }


@pytest.fixture(scope='module')
def single_execution(scan_app_harness):
    single = copy_project(FULL, scan_app_harness.scratch / 'single', iterations=1)
    return {
        'name': files(single)[17].name,
        'single': scan_app_harness.invoke('single', single, 17),
        'reopened': scan_app_harness.invoke('inventory', Path(str(single) + '-saved')),
    }


@pytest.fixture(scope='module')
def bundle_execution(scan_app_harness):
    root = scan_app_harness.scratch
    collection = root / 'bundle-collection'
    collection.mkdir()
    environment = example_environment(collection, BUNDLED_SCAN)
    archive = collection / 'example-collection/projects' / (BUNDLED_SCAN + '.zip')
    packed = hashlib.sha256(archive.read_bytes()).hexdigest()
    answer = scan_app_harness.invoke(
        'bundle',
        BUNDLED_SCAN,
        root / 'saved-bundle',
        ROOT / 'docs/user/cli' / BUNDLED_SCAN / 'project',
        environment=environment,
    )
    answer['collectionKept'] = hashlib.sha256(archive.read_bytes()).hexdigest() == packed
    return answer


@pytest.fixture(scope='module')
def readonly_execution(scan_app_harness):
    root = scan_app_harness.scratch
    readonly = copy_project(FULL, root / 'readonly', iterations=1)
    paths = list(readonly.rglob('*'))
    try:
        for path in paths:
            path.chmod(0o555 if path.is_dir() else 0o444)
        readonly.chmod(0o555)
        return scan_app_harness.invoke('readonly', readonly, root / 'saved-readonly')
    finally:
        readonly.chmod(0o755)
        for path in paths:
            path.chmod(0o755 if path.is_dir() else 0o644)


@pytest.fixture(scope='module')
def lazy_execution(scan_app_harness):
    harness, observed = scan_app_harness, {}
    twenty = scale_project(harness, harness.scratch / 'lazy-20', 20)
    observed['lazySelected'] = harness.invoke('select', twenty, observe=True)
    observed['eager'] = harness.invoke('eager', twenty, observe=True)
    observed['lazyNames'] = files(twenty)
    for mode in MODES:
        analysis = twenty / 'analysis/analysis.edi'
        analysis.write_text(
            analysis.read_text().replace(
                '_fitting_mode.type sequential', '_fitting_mode.type ' + mode
            )
        )
        for old in (twenty / 'analysis').glob('results*.csv'):
            old.unlink()
        observed['lazy-' + mode] = harness.invoke('run', twenty, observe=True)
    return observed


@pytest.fixture(scope='module')
def large_evolution(scan_app_harness):
    harness = scan_app_harness
    projection = scale_project(harness, harness.scratch / 'evolution-projection', 100000)
    projection_csv(projection, 100000)
    return harness.invoke('evolution', projection)


@pytest.mark.parametrize('mode', MODES)
def test_start_dispatches_the_real_162_file_worker(mode_run):
    actual = mode_run['app']
    assert actual.get('entered') and actual.get('ended'), (
        'Scan run: Start must enter and finish the real app worker'
    )
    assert actual['workerOffOwner'], (
        'Scan run: optimizer work must execute off the GUI owner thread'
    )
    assert actual['completed'] == 162, 'Scan run: the real worker must complete all 162 datasets'
    assert_work(actual['work'], mode_run['files'], 'run')


@pytest.mark.parametrize('mode', MODES)
@pytest.mark.parametrize('dataset', DATASETS)
def test_every_162_file_csv_row_equals_the_independent_driver(mode_run, dataset):
    actual = read_csv(mode_run['app'].get('csv', ''))
    assert len(actual) == 162, (
        'Scan run, consistency: app CSV must contain every one of the 162 datasets'
    )
    assert_cell_row(actual[dataset], mode_run['reference'][dataset])


def test_parity_gate_rejects_one_changed_cell(sequential_run):
    row = sequential_run['reference'][81]
    damaged = copy.deepcopy(row)
    damaged['fit_result.reduced_chi_square'] = str(
        float(row['fit_result.reduced_chi_square']) + 0.375
    )
    with pytest.raises(AssertionError, match='every CSV cell'):
        assert_cell_row(damaged, row)


@pytest.mark.parametrize('dataset', DATASETS)
def test_fitted_selection_projects_csv_values_errors_and_calculated_pattern(
    projection_execution, dataset
):
    execution = projection_execution
    selected = execution['inventory'].get('selected', [])
    assert len(selected) == 162, (
        'Datasets: each fitted CSV row must be selectable in the actual view model'
    )
    actual = selected[dataset]
    expected = execution['projectionReference']['selected'][dataset]
    assert actual['index'] == dataset, 'Datasets: selection must name the requested dataset index'
    for name, value in expected['parameters'].items():
        assert name in actual['parameters'], (
            'Datasets: every fitted CSV parameter must reach the displayed parameter table'
        )
        assert actual['parameters'][name] == pytest.approx(value, nan_ok=True), (
            'Datasets: selected CSV values and uncertainties must reach the actual parameter items'
        )
    assert len(actual['pattern']) == len(expected['pattern']), (
        'Datasets: selected pattern must use its full measured grid'
    )
    for actual_point, expected_point in zip(actual['pattern'], expected['pattern'], strict=True):
        assert actual_point == pytest.approx(expected_point, rel=2e-12, abs=1e-10), (
            'Datasets: selected measured and calculated points must equal the independent '
            'crysta projection'
        )


@pytest.mark.parametrize('dataset', DATASETS)
def test_unfitted_selection_uses_own_measurement_and_template_calculation(
    unfitted_execution, dataset
):
    execution = unfitted_execution
    selected = execution['unfitted'].get('selected', [])
    assert len(selected) == 162, 'Datasets: every unfitted scan input must be selectable'
    expected = execution['unfittedReference']['selected'][dataset]['pattern']
    actual = selected[dataset]['pattern']
    assert len(actual) == len(expected), (
        'Datasets: an unfitted input must expose its own complete measured grid'
    )
    for actual_point, expected_point in zip(actual, expected, strict=True):
        assert actual_point == pytest.approx(expected_point, rel=2e-12, abs=1e-10), (
            'Datasets: unfitted measurement comes from its file and calculation from the '
            'unchanged template'
        )
    assert selected[dataset]['parameters'] == selected[0]['parameters'], (
        'Datasets: selecting an unfitted file must leave every displayed parameter unchanged'
    )


def test_initial_dataset_and_labels_follow_template_and_independent_extract(
    projection_execution, unfitted_execution
):
    execution = projection_execution
    inventory = execution['inventory']
    assert inventory['initial'] == 17, (
        'Datasets: opening a declared template starts on that dataset'
    )
    assert unfitted_execution['unfitted']['initial'] == 0, (
        'Datasets: without a declared template the first dataset is selected'
    )
    assert len(inventory['rows']) == 162, (
        'Datasets: the explorer must expose all 162 file identities'
    )
    for index, row in enumerate(inventory['rows']):
        path = execution['projectionFiles'][index]
        temperature = re.search(r'^TEMP\s+([0-9.]+)', path.read_text(), re.MULTILINE).group(1)
        assert row['file'] == path.name, (
            'Datasets: explorer file names must retain the independent scan order'
        )
        assert path.name in row['label'], 'Datasets: selector labels must identify the data file'
        assert float(temperature) == float(row['extracted'][0].split()[0]), (
            'Datasets: labels must project the independent file header temperature'
        )
        assert row['extracted'][0].endswith(' K'), (
            'Datasets: temperature extraction must retain its kelvin unit'
        )
        assert row['isTemplate'] == (index == 17), (
            'Result tagging: exactly the declared dataset is the template'
        )


def test_evolution_all_parameter_values_errors_and_both_axes_equal_csv(projection_execution):
    execution = projection_execution
    rows = execution['projectionRows']
    # The fixture declares this offset free under its model name (ADR-0036).
    csv_names = {
        name.removesuffix('.uncertainty') for name in rows[0] if name.endswith('.uncertainty')
    }
    model_to_csv = {
        name.replace('.instrument.twotheta_offset', '.instrument.calib_twotheta_offset'): name
        for name in csv_names
    }
    expected_names = SCAN_FREE_PARAMETER_NAMES | set(model_to_csv)
    # The chart also draws how well each dataset was fitted, by the agreement factors of its row.
    quality = {
        name for name in rows[0] if name.startswith(('fit_result.reduced_chi', 'fit_result.r_'))
    }
    assert len(quality) == 5, (
        'Evolution tab: the witness row records chi-square and four R factors'
    )
    model_to_csv.update({name: name for name in quality})
    expected_names |= quality
    columns = execution['evolution'].get('columns', [])
    assert (
        len(columns) == len(expected_names)
        and {column['name'] for column in columns} == expected_names
    ), 'Evolution tab: every fitted CSV parameter must be selectable, without metadata columns'
    for column in columns:
        name = model_to_csv[column['name']]
        for axis in column['axes']:
            assert axis['count'] == 162 and len(axis['points']) == 162, (
                'Evolution tab: the small full run preserves every fitted point'
            )
            for index, point in enumerate(axis['points']):
                row = rows[index]
                # Disk contract admits the extract target or its declared rule id.
                extract = next(name for name in execution['extractNames'] if name in row)
                x = float(row[extract]) if axis['mode'] == 0 else index + 1
                y, error = float(row[name]), float(row.get(name + '.uncertainty') or 0)
                assert point == pytest.approx([x, y, y - error, y + error]), (
                    'Evolution tab: rendered x, y and error endpoints must project the disk CSV '
                    'cells'
                )
            if axis['mode'] == 0:
                assert 'K' in axis['title'], (
                    'Evolution tab: the extracted-temperature axis must display its unit'
                )


def synthetic_evolution_column(columns, expected_names=None):
    by_name = {column['name']: column for column in columns}
    if expected_names is None:
        expected_names = {
            'cosio.cell.length_a',
            'd20.background.1.intensity',
            'fit_result.reduced_chi_square',
        }
        assert columns[-1]['name'] == 'fit_result.reduced_chi_square', (
            'Evolution tab: the fit quality follows every parameter in the list'
        )
    assert (
        len(columns) == len(by_name) == len(expected_names) and set(by_name) == expected_names
    ), 'Evolution tab: list all free model parameters once and exclude CSV metadata'
    assert all(
        not axis['points'] and axis['count'] == 0
        for name, column in by_name.items()
        if name != 'cosio.cell.length_a' and not name.startswith('fit_result.')
        for axis in column['axes']
    ), 'Evolution tab: an unrecorded free parameter must have no fabricated points'
    return by_name['cosio.cell.length_a']


def test_evolution_without_extract_uses_one_based_file_index(index_evolution):
    columns = index_evolution.get('columns', [])
    names = SCAN_FREE_PARAMETER_NAMES | {'fit_result.reduced_chi_square'}
    column = synthetic_evolution_column(columns, names)
    axis = column['axes'][0]
    assert [point[0] for point in axis['points']] == [1, 2, 3], (
        'Evolution tab: without an extracted x value, points use the one-based file index'
    )


def test_evolution_point_click_changes_the_shared_selection(projection_execution):
    execution = projection_execution
    clicked = execution['click'].get('clicked', [])
    assert clicked, 'Evolution tab: an actual pointer event must reach a rendered fitted point'
    assert clicked[0]['selected'] == clicked[0]['wanted'] == clicked[0]['selector'], (
        'Evolution tab: clicking a point updates the dataset shared by the pattern, '
        'explorer and selector'
    )
    expected = execution['projectionReference']['selected'][clicked[0]['wanted']]['parameters']
    for name, value in expected.items():
        assert clicked[0]['parameters'][name] == pytest.approx(value), (
            'Evolution tab: point selection must update displayed fitted parameter values '
            'and errors'
        )


@pytest.mark.parametrize('mode', MODES)
def test_stop_undo_continue_and_template_edit_exercise_real_worker(mode_run, mode_flow):
    flow = mode_flow
    assert all(
        flow['originalFiles'][name] is not None
        for name in ('results.csv', 'results-provenance.csv', 'scan-run.json')
    ), 'Reset fits: its witness starts with CSV, provenance and run-summary files present'
    assert flow['fitted']['available'], (
        'Refit: the seeded previous-generation results enable replacement before Reset'
    )
    assert all(value is None for value in flow['resetFiles'].values()), (
        'Reset fits: every CSV, provenance and run-summary file must be cleared'
    )
    assert flow['resetState']['available'] and not flow['resetState']['continuable'], (
        'Reset fits: no fitted datasets re-enables Start rather than Continue'
    )
    assert flow['resetUndoKept'], (
        'Reset fits: Undo takes the older edit back and brings no removed result file back'
    )
    assert flow['stop']['entered'] and flow['stop']['completed'] == 40, (
        'Stop and continue: Stop after file 40 must reach the real worker boundary'
    )
    assert len(read_csv(flow['partial'])) == 40, (
        'Stop and continue: stopping keeps exactly the first 40 CSV rows'
    )
    assert flow['stop']['after']['continuable'], (
        'Stop and continue: a partial unedited run must permit continuation'
    )
    assert not flow['stop']['after']['following'], 'Follow: it must be off after a stopped run'
    assert flow['stop']['after']['canUndo'], (
        'Undo: the edit made before a partial run stays undoable after it'
    )
    assert flow['runUndoKept'], (
        'Undo: taking the older edit back leaves every result file as the partial run made it'
    )
    assert flow['continue']['completed'] == 122 and flow['prefixKept'], (
        'Stop and continue: continuation keeps the prefix and fits only files 41 through 162; '
        f'worker report: {flow["continue"]}'
    )
    expected = mode_run['files']
    assert_work(flow['work'], expected[40:], 'continue')
    assert flow['edited']['available'] and flow['refit']['entered'], (
        'Refit: editing a completed scan enables fitting without Reset'
    )
    assert flow['refit']['completed'] == len(expected) and flow['refitReplaced'], (
        'Refit: the edited template replaces every dataset result, including already fitted files'
    )
    assert_work(flow['work'], expected, 'refit')
    assert flow['refitCurrent'] and flow['refitUndoKept'] and flow['refitUndoStale'], (
        'Refit Undo: the setting edit goes back, the new results stay and are then outdated'
    )
    assert (
        flow['editKept']
        and flow['staleFit']
        and flow['staleEvolution']
        and flow['oldResultsVisible']
    ), (
        'Result tagging: old CSV results remain visible with actual fit and Evolution '
        'outdated state and Evolution marker'
    )
    assert all(value is None for value in flow['editResetFiles'].values()), (
        'Reset fits: clearing stale results removes every result and provenance file'
    )
    assert flow['editResetUndoKept'], (
        'Reset fits: Undo brings none of the removed outdated results back'
    )
    assert flow['restart']['completed'] == 162, (
        'Reset fits: clearing completed results makes Start refit all datasets from the template'
    )
    assert_work(flow['work'], expected, 'restart')


@pytest.mark.parametrize('mode', MODES)
def test_continue_starts_at_first_unfitted_and_skips_later_fitted_datasets(
    scan_app_harness, mode_run, mode
):
    holes = copy_project(FULL, scan_app_harness.scratch / (mode + '-holes'), mode, iterations=1)
    (holes / 'analysis/results.csv').write_text(
        csv_text([
            row for index, row in enumerate(mode_run['reference']) if index not in {17, 41, 115}
        ])
    )
    actual = scan_app_harness.invoke('run', holes, observe=True)
    assert actual['before']['available'] and actual['before']['continuable'], (
        'Continue fitting: an incomplete scan stays enabled even when later datasets are fitted'
    )
    assert actual['entered'] and actual['completed'] == 3, (
        'Continue fitting: only the three unfitted datasets reach the real worker; '
        f'worker report: completed={actual["completed"]}, '
        f'refusal={actual.get("refusal", "")}'
    )
    expected = mode_run['files']
    assert_work(actual['work'], [expected[index] for index in (17, 41, 115)], 'run')
    # ADR-0116, 12: a scan whose every dataset is fitted can be fitted again as a new run.
    assert actual['after']['available'] and not actual['after']['continuable'], (
        'Continue fitting: completing the last missing datasets leaves nothing to continue; '
        'the next fit is a new run of all datasets'
    )


@pytest.mark.parametrize('mode', MODES)
def test_follow_tracks_worker_and_manual_selection_until_reenabled(mode_run, mode_flow):
    flow = mode_flow
    assert_follow_observations(flow, mode_run['files'])
    changed = copy.deepcopy(flow)
    changed_event = next(event for event in changed['events'] if event['stage'] == 'stop')
    changed_event['pattern'][0][1] += abs(changed_event['pattern'][0][1]) + 1.0
    with pytest.raises(AssertionError, match='Follow:'):
        assert_follow_observations(changed, mode_run['files'])


def assert_follow_observations(flow, paths):
    events = [event for event in flow.get('events', []) if event['stage'] == 'stop']
    assert len(events) == 40, (
        'Follow: worker-driven observations must reach every pre-stop dataset'
    )
    assert not flow['stop']['before']['following'], 'Follow: it is off before a scan'
    template = template_measured(FULL / 'experiments/d20.edi')
    shown_followed = []
    for index, event in enumerate(events):
        state = event['state']
        assert event['projectionReady'], (
            'Follow: each observation reaches its fitted count; manual selection settles '
            'its independent measured columns'
        )
        expected = 17 if 13 <= index <= 20 else index
        assert state['scanning'] and state['running'], (
            'Follow: observations must occur while the actual worker scan runs'
        )
        assert state['following'] == (not 13 <= index <= 20), (
            'Follow: a manual selection turns it off and pressing Follow turns it back on'
        )
        assert state['selected'] == expected, (
            'Follow: the displayed dataset must track worker progress or the manual choice'
        )
        points = event['pattern']
        shown = event['patternFile']
        assert shown == '_template' or shown in {path.name for path in paths}, (
            'Follow: every actual pattern identifies independently supplied measured bytes'
        )
        if not state['following']:
            assert shown == paths[17].name, (
                'Follow: the manual selection must display its own independently measured pattern'
            )
        elif shown != '_template':
            shown_index = next(i for i, path in enumerate(paths) if path.name == shown)
            assert shown_index <= index, (
                'Follow: a deferred frame must belong to an already completed scan file'
            )
            shown_followed.append(shown_index)
        expected_points = (
            template
            if shown == '_template'
            else measured(next(path for path in paths if path.name == shown))
        )
        assert len(points) == len(expected_points), (
            'Follow: the shown worker/manual dataset must expose its measured pattern'
        )
        for sample in (0, len(points) // 2, len(points) - 1):
            assert points[sample][:3] == pytest.approx(expected_points[sample]), (
                'Follow: a published pattern must contain its independently identified '
                'measured columns'
            )

    assert shown_followed, (
        'Follow: the actor must observe an actual fitted-file frame while the scan is running'
    )
    final_points = flow['stop']['afterPattern']
    final_reference = measured(paths[39])
    assert flow['stop']['after']['selected'] == 39 and len(final_points) == len(final_reference), (
        'Follow: Stop settles the final completed dataset and its complete measured pattern'
    )
    for sample in (0, len(final_points) // 2, len(final_points) - 1):
        assert final_points[sample][:3] == pytest.approx(final_reference[sample]), (
            'Follow: the settled final pattern must belong to the last completed dataset'
        )


def test_single_fit_persists_template_tag_and_selection(single_execution):
    single, reopened = single_execution['single'], single_execution['reopened']
    assert single['run']['entered'] and single['run']['ended'], (
        'Template: a single fit on the selected dataset must actually run'
    )
    assert not single['followingBefore'] and not single['followingAfter'], (
        'Follow: it is disabled in single mode'
    )
    assert not single['saveError'], 'Template: Save As must persist the fitted project'
    # ADR-0154: a single fit leaves the scan's start alone, and its saved result names the dataset.
    name = single_execution['name']
    assert re.search(
        r'^_fit_result\.message\s.*\(' + re.escape(name) + r'\)', single['analysis'], re.MULTILINE
    ), 'Template: the saved result of a single fit must name the dataset it was fitted on'
    assert [index for index, row in enumerate(single['rows']) if row.get('isTemplate')] == [0], (
        'Result tagging: the start dataset stays the first one after a single fit of another'
    )
    assert reopened['initial'] == 0, (
        'Template: reopening the saved single result selects the unchanged start dataset'
    )
    assert reopened['selected'][17]['parameters'] == single['result'], (
        'Template: saved template parameter values and uncertainties must round-trip'
    )


def test_bundle_scan_uses_temporary_copy_and_save_as_retains_results(
    bundle_execution, readonly_execution
):
    for bundle, count in [(bundle_execution, 213), (readonly_execution, 162)]:
        assert bundle.get('opened'), (
            'Temporary working copy: catalogue and retained 162-file fixture vehicles must open'
        )
        assert bundle['needsSaveAs'], (
            'Temporary working copy: bundled and retained read-only inputs require Save As'
        )
        assert not bundle['path'].startswith(':/') and '/docs/user/' not in bundle['path'], (
            'Temporary working copy: the worker writes into the extracted writable project'
        )
        assert bundle['run']['entered'] and bundle['run']['completed'] == count, (
            'Temporary working copy: each complete scan keeps its declared file population'
        )
        assert bundle['beforeSave'], (
            'Temporary working copy: fitted CSV bytes must exist before Save As'
        )
        assert bundle['saved'] and not bundle['afterNeedsSaveAs'], (
            'Save As: the working copy must become a saved project'
        )
        assert bundle['afterSave'] == bundle['beforeSave'], (
            'Save As: every working result byte travels with the project'
        )


def assert_lazy_trace(trace, paths):
    ordered = [str(path.resolve()) for path in paths]
    by_address = {name: index for index, name in enumerate(ordered)}
    by_name = {path.name: index for index, path in enumerate(paths)}
    future, selected = set(), {0}
    next_file, work, opened = 0, 0, False
    for line in trace:
        cells = line.split('\t')
        assert cells[0] != 'unresolved', (
            'Scale: every observed native open must retain its resource identity'
        )
        if cells[0] == 'work':
            assert cells[2] in by_name, (
                'Scale: every worker receipt must identify a declared scan file'
            )
            index = by_name[cells[2]]
            assert index == next_file, (
                'Scale: native worker receipts retain the independent file order'
            )
            next_file = index + 1
            work += 1
            future = {index for index in future if index >= next_file}
        elif cells[0] == 'select':
            selected.add(int(cells[1]))
        elif len(cells) == 2 and cells[1] in by_address:
            opened = True
            index = by_address[cells[1]]
            if index >= next_file:
                future.add(index)
        assert all(index <= next_file + 4 for index in future - selected), (
            'Scale: read-ahead cannot jump beyond the next four unselected datasets'
        )
        assert len(future - selected - {next_file}) <= 4, (
            'Scale: native reads may reach only fitted or selected data and four read-ahead files'
        )
    assert opened, 'Scale: the observer must reach actual scan input opens'
    return work


@pytest.mark.parametrize('mode', MODES)
def test_lazy_reads_remain_bounded_through_later_and_independent_worker_windows(
    lazy_execution, mode
):
    execution = lazy_execution
    actual = execution['lazy-' + mode]
    assert actual['entered'] and actual['completed'] == 20, (
        'Scale: later read windows must exercise a real completed worker scan'
    )
    assert assert_lazy_trace(actual['trace'], execution['lazyNames']) == 20, (
        'Scale: the read observer must reach every dataset boundary in each scan mode'
    )


def test_lazy_selected_inputs_read_only_explicitly_selected_files(lazy_execution):
    execution = lazy_execution
    actual = execution['lazySelected']
    assert [selection['index'] for selection in actual['selected']] == [0, 19, 19, 0], (
        'Scale: the selected-input exercise must reach the requested distant datasets'
    )
    assert_lazy_trace(actual['trace'], execution['lazyNames'])


def test_lazy_gate_rejects_real_eager_native_payload_reads(lazy_execution):
    execution = lazy_execution
    actual = execution['eager']
    assert actual['eagerRead'] == 20, (
        'Scale: the escape must actually read all synthetic native payloads'
    )
    with pytest.raises(AssertionError, match=r'next four|four read-ahead'):
        assert_lazy_trace(actual['trace'], execution['lazyNames'])


def test_large_evolution_thins_points_and_regression_bucket_partition_preserves_extrema(
    large_evolution,
):
    columns = large_evolution.get('columns', [])
    column = synthetic_evolution_column(columns)
    for axis in column['axes']:
        points = axis['points']
        assert 0 < len(points) <= 5000, (
            'Evolution tab: large scans draw at most the packet thinning threshold'
        )
        values = [point[1] for point in points]
        assert min(values) == pytest.approx(10.125), (
            'Evolution tab: thinning must preserve the closed-form global minimum'
        )
        assert max(values) == pytest.approx(10.135), (
            'Evolution tab: thinning must preserve the closed-form global maximum'
        )
        if axis['mode'] == 1:
            # Regression pin for the existing uniform x-bucket partition (40 files here).
            # Numeric values/errors remain independent closed-form CSV references.
            indexed = {round(point[0]) - 1: point for point in points}
            for start in range(0, 100000, 40):
                bucket = range(start, min(start + 40, 100000))
                minimum = min(bucket, key=lambda index: (index * 37) % 1001)
                maximum = max(bucket, key=lambda index: (index * 37) % 1001)
                assert minimum in indexed and maximum in indexed, (
                    'Evolution tab: each thinning bucket must retain both independent closed-form '
                    'extrema'
                )
            for index, point in indexed.items():
                value = 10.125 + ((index * 37) % 1001) / 100000
                error = 0.000125 + (index % 7) / 1000000
                assert point == pytest.approx([index + 1, value, value - error, value + error]), (
                    'Evolution tab: thinning retains original dataset identity, value and error '
                    'endpoints'
                )


def test_template_tag_is_blue_in_the_actual_table_and_selector(projection_execution):
    tags = projection_execution['click'].get('templateTags', [])
    assert {tag['site'] for tag in tags} == {'table', 'selector'}, (
        'Result tagging: actual table and selector must both mark the start dataset'
    )
    for tag in tags:
        if tag['site'] == 'table':
            assert tag['name'] == 'datasets.start.17', (
                'Result tagging: only the declared start dataset has its Start button checked'
            )
            continue
        red, green, blue = tag['color']
        assert tag['text'] == 'Start' and blue > max(red, green), (
            'Result tagging: the rendered Start word must use a blue accent'
        )


@pytest.mark.parametrize('kind', ['bundle', 'readonly'])
def test_original_bundle_or_readonly_tree_is_unchanged_and_reopens_fresh(request, kind):
    actual = request.getfixturevalue(kind + '_execution')
    assert actual.get('opened') and actual['needsSaveAs'], (
        'Temporary working copy: bundled and read-only inputs must open in a Save As copy'
    )
    assert actual['sourceBefore'] and actual['sourceBefore'] == actual['sourceAfter'], (
        'Temporary working copy: fitting and Save As cannot write into any original '
        'data or metadata file'
    )
    assert kind == 'readonly' or actual['collectionKept'], (
        'Temporary working copy: fitting an example leaves its file in the collection unchanged'
    )
    assert actual['freshOpened'] and not actual['freshCSV'], (
        'Temporary working copy: reopening the original begins with its own unmodified results'
    )
    assert actual['run']['entered'] and actual['beforeSave'], (
        'Temporary working copy: the writable temporary project must actually produce fit results'
    )
    assert actual['saved'] and actual['afterSave'] == actual['beforeSave'], (
        'Save As: temporary scan results must persist with the chosen project'
    )
    for name, digest in actual['sourceBefore'].items():
        if name.endswith('.dat'):
            assert actual['savedTree'].get(name) == digest, (
                'Save As: all original scan measurements retain their bytes in the saved project'
            )


def test_joint_can_be_selected_in_a_scan_project(tmp_path, scan_app_harness):
    joint = scan_app_harness.invoke('joint', copy_project(SMALL, tmp_path / 'joint'))
    assert (joint['before'], joint['after']) == ('sequential', 'joint'), (
        'The real scan-project model switches from Sequential to Joint'
    )
    assert not joint['error'], 'A valid Joint scan mode selection emits no refusal'


def test_cached_scan_reads_require_the_published_row_identity(tmp_path, scan_app_harness):
    root = copy_project(SMALL, tmp_path / 'rows')
    observed = scan_app_harness.invoke('cached-row-publication', root, deadline=120)
    assert observed['original'], 'The cached index must first read its own original row'
    assert 'changed under the app' in observed['refusal'], (
        'An atomic same-length replacement at the same offset must refuse the stale row'
    )
    assert observed['relisted'], 'An explicit reindex admits the new result generation'
    assert not observed['appendError'] and observed['live'], (
        'A live appended row added through the real event entry is immediately readable'
    )


def test_continued_scan_only_creates_fit_undo_for_a_new_pass(tmp_path, scan_app_harness):
    root = copy_project(SMALL, tmp_path / 'passes', iterations=2)
    observed = scan_app_harness.invoke('scan-pass-undo', root, deadline=120)
    continuation = observed['continued']
    assert continuation['entered'] and continuation['before']['continuable'], (
        'After reopen the stopped prefix must take the real Continue route'
    )
    assert continuation['completed'] == len(files(root)) - 1, (
        'Continuing must process the missing files while retaining the prefix'
    )
    assert not continuation['before']['canUndo'] and not continuation['after']['canUndo'], (
        'A continued pass never installs a Fit Undo record'
    )
    refit = observed['refit']
    assert refit['entered'] and refit['completed'] == len(files(root)), (
        'A new pass over complete results fits every declared file again'
    )
    # ADR-0149, 7: a run that replaces a scan's results cannot be undone.
    assert not refit['after']['canUndo'] and not observed['restored'], (
        'A new pass replaces the earlier results for good and offers no Undo of its own'
    )


@pytest.mark.skipif(
    not hasattr(os, 'sched_getaffinity') or not shutil.which('taskset'),
    reason='requires a Linux scheduler affinity mask',
)
def test_cores_choices_and_auto_follow_a_restricted_mask(tmp_path, scan_app_harness):
    cpu = min(os.sched_getaffinity(0))
    observed = scan_app_harness.invoke('affinity-cores', tmp_path, deadline=30, cpus=(cpu,))
    assert (observed['count'], observed['automatic']) == (1, 1), (
        'Visible cores and Auto both use the one CPU the scheduler admitted'
    )
    assert observed['choices'] == [0, 1] and observed['labels'] == ['Auto · 1', 'All · 1'], (
        'The real Cores list names Auto and All at their admitted counts'
    )


def authored_batch_scan(target, *, mode, count):
    from tests.fixtures.parametric_series import cases  # noqa: PLC0415

    fixture = Path(cases.__file__).parent / 'cubic'
    shutil.copytree(fixture, target)
    experiment = target / 'experiments/0_zeta.edi'
    cases.set_cubic_widths(experiment, '0.26()' if mode == 'joint' else '0.15')
    model = target / 'structures/phase.edi'
    model.write_text(model.read_text().replace('()', ''))
    analysis = target / 'analysis/analysis.edi'
    analysis.write_text(
        '_edi.schema_version 3\n_fitting_mode.type ' + mode + '\n'
        '_minimizer.max_iterations 40\n_minimizer.chi_square_tolerance 1e-10\n'
        '_sequential_fit.data_dir scan\n_sequential_fit.file_pattern p?.xy\n'
    )
    if mode == 'joint':
        cases.append_shared(target, ['zeta.instrument_profile.broad_gauss_w'])
    x, y, sigma = np.loadtxt(fixture / 'scan/p0.xy').T
    for path in (target / 'scan').glob('*.xy'):
        path.unlink()
    # The frozen pattern has amplitude 2 and a flat background of 2.
    amplitudes = (2.3, 1.8, 2.7, 1.95, 2.1, 1.6, 2.85, 1.75, 2.55)
    for i, amplitude in enumerate(amplitudes[:count]):
        intensity = 2 + (y - 2) * amplitude / 2
        np.savetxt(target / 'scan' / f'p{i}.xy', np.column_stack((x, intensity, sigma)))
    return target


def test_app_parallel_fits_matches_the_main_batch_route(tmp_path, scan_app_harness):
    available = (
        len(os.sched_getaffinity(0)) if hasattr(os, 'sched_getaffinity') else (os.cpu_count() or 1)
    )
    if available < 8:
        pytest.skip('exercising the app choice of eight needs eight admitted CPUs')
    source = authored_batch_scan(tmp_path / 'inputs', mode='sequential', count=9)
    reference = shutil.copytree(source, tmp_path / 'main-batches')
    chained = shutil.copytree(source, tmp_path / 'pure-chain')
    observed = scan_app_harness.invoke(
        'sequential-batch-app', source, reference, chained, deadline=120
    )
    assert observed['chosen'] == '8' and observed['run']['entered'], (
        'The real app analysis setting selects eight simultaneous Sequential fits'
    )
    app_rows, main_rows, chain_rows = map(
        read_csv, (observed['app'], observed['reference'], observed['chain'])
    )
    assert len(app_rows) == len(main_rows) == len(chain_rows) == 9, (
        'Both routes fit one complete eight-file batch and its one-file tail'
    )
    for rows in (app_rows, main_rows, chain_rows):
        for row in rows:
            row['file_path'] = Path(row['file_path']).name
    assert len(observed['batchStarts']) == len(observed['chainStarts']) == 9, (
        'Both core controls report a real input value for every point'
    )
    assert observed['chainStarts'] != observed['batchStarts'], (
        'The fixture distinguishes the eight-file predecessor rule from the pure chain'
    )
    assert observed['appStarts'] == observed['batchStarts'], (
        'The app-selected count reaches the engine starts governed by the main batch route'
    )
    assert app_rows == main_rows, 'The app-selected count matches the batch rows from main'


def test_joint_result_keeps_accepted_round_history_after_file_publication(
    tmp_path, scan_app_harness
):
    root = authored_batch_scan(tmp_path / 'joint', mode='joint', count=3)
    observed = scan_app_harness.invoke('joint-round-history', root, deadline=120)
    assert len(observed['emitted']) >= 2 and 'row' in observed['order'], (
        'The real Joint solver must accept multiple iterations and replay fitted file rows'
    )
    assert observed['order'].index('row') > max(
        i for i, event in enumerate(observed['order']) if event == 'step'
    ), 'Joint accepted iterations precede replay and publication of the fitted files'
    assert observed['saved'] == observed['emitted'], (
        'The outcome retains precisely the series iteration values after per-file replay'
    )
    assert observed['iterations'] == observed['emitted'][-1][0], (
        'The terminal iteration count names the last accepted Joint round'
    )


@pytest.mark.parametrize('axis', ['native', 'd', 'd-constant'])
def test_joint_fit_projects_the_actual_iterate_slice_for_the_selected_bank(
    tmp_path, scan_app_harness, axis
):
    import edi  # noqa: PLC0415 - generate the private measured series only for this test

    from tests.fixtures.joint_series import cases  # noqa: PLC0415
    from tests.fixtures.parametric_series import cases as sharing  # noqa: PLC0415

    root = cases.generated_series(tmp_path / 'joint-banks', edi, mode='joint')
    sharing.append_shared(root, ['zeta.instrument_profile.broad_gauss_w'])
    experiment = root / 'experiments/0_zeta.edi'
    experiment.write_text(
        sharing.replace_line(
            experiment.read_text(),
            '_instrument_profile.broad_gauss_w 0.15',
            '_instrument_profile.broad_gauss_w 0.17()',
        )
    )
    if axis == 'd-constant':
        # Hold the later bank's positive phase scale so its accepted curve still varies.
        later = root / 'experiments/1_alpha.edi'
        scale = f'phase {cases.SCALES[0][1]}'
        text = later.read_text()
        later.write_text(sharing.replace_line(text, scale + '()', scale))
        for path in (root / 'scan').glob('*_b1.xy'):
            triples = (row.split() for row in path.read_text().splitlines())
            path.write_text(''.join(f'{x} 30.75 {sigma}\n' for x, _, sigma in triples))
    observed = scan_app_harness.invoke(
        'joint-live-slice', root, 'native' if axis == 'native' else 'd', deadline=120
    )
    assert observed['entered'] and observed['iteration'] > 0 and observed['emitted'] == 1, (
        'The live chart must receive a real accepted iterate of the Joint worker'
    )
    assert observed['bank'] == cases.BANKS[1] and len(observed['expected']) > 10, (
        'The chart selects the second experiment and observes its nontrivial fitted grid'
    )
    assert observed.get('point') in cases.POINTS, (
        'The actor compares with the accepted slice for the dataset Follow actually shows'
    )
    if axis == 'd-constant':
        measured = root / 'scan' / f'{observed["point"]}_b1.xy'
        assert {row.split()[1] for row in measured.read_text().splitlines()} == {'30.75'}, (
            'The selected later bank has identical positive measured counts at every coordinate'
        )
        assert len({value for _, value in observed['expected']}) > 10, (
            'A varying accepted curve distinguishes the d projection from its reversal'
        )
    assert observed['live'], (
        f'The second experiment uses the accepted intensity on {axis} while the fit is running'
    )
    for (x, calculated), (expected_x, accepted) in zip(
        observed['actual'], observed['expected'], strict=True
    ):
        assert x == pytest.approx(expected_x, rel=0, abs=1e-10), 'Use the selected bank grid'
        assert calculated == accepted, 'The displayed sample is from the accepted iterate'


@pytest.mark.parametrize('scenario', ['bank', 'notes', 'staging', 'identical'])
def test_save_uses_the_generation_the_app_indexed(tmp_path, scan_app_harness, scenario):
    import edi  # noqa: PLC0415 - generate the private two-bank series for this observer

    from tests.fixtures.joint_series import cases  # noqa: PLC0415

    root = cases.generated_series(tmp_path / 'joint', edi, mode='joint', varying=False)
    observed = scan_app_harness.invoke('save-generation', root, scenario, deadline=120)
    assert 'sameRows' in observed, 'The Session-owned generation observation must finish: ' + str(
        observed.get('error')
    )
    if scenario == 'identical':
        # ADR-0116, 12: a completed series is fitted again from its latest result, so its
        # numbers move.
        assert observed['sameDatasets'], 'The second Joint run keeps every point of the main table'
        assert observed['second']['entered'] and observed['second']['ended'], (
            'The second Joint run enters Fit and reaches its terminal state'
        )
        assert observed['republished'], (
            'The second Joint run actually publishes another identical point table'
        )
        assert observed['written'] and not observed['error'], (
            'The app adopts its own second publication and can immediately Save As'
        )
    else:
        assert observed['sameRows'], 'The bytes of the main point table must be identical'
        assert observed['replaced'], 'The external stimulus changed a generation file'
        assert observed['error'] and not observed['written'], (
            'A Save As that would combine different generations must refuse publication'
        )


@pytest.mark.parametrize('route', ['save-as', 'save-after-save-as'])
@pytest.mark.parametrize(
    'file',
    [
        'results.csv',
        'results_experiments.csv',
        'scan-notes.csv',
        'scan-run.json',
    ],
)
def test_bounded_scan_save_names_the_changed_file(tmp_path, scan_app_harness, file, route):
    import edi  # noqa: PLC0415 - generate the private observations

    from tests.fixtures.joint_series import cases  # noqa: PLC0415

    root = cases.generated_series(tmp_path / 'bounded', edi, mode='joint', varying=False)
    observed = scan_app_harness.invoke('bounded-scan-save', root, route, file, deadline=120)
    assert 'ownSaveError' in observed, 'The bounded save actor must drive a real fitted project'
    assert not observed['ownSaveError'], 'edi can Save its own completed fit'
    assert not observed['adoptionError'], 'Save As adopts the fitted generation that edi wrote'
    assert not observed['cleanSaveError'], 'An immediate Save recognises the adopted generation'
    assert file in observed['refusal'], (
        'The refused save names the exact generation file changed since the last read or write'
    )
    assert observed['unchanged'], 'Refusing a save preserves the external replacement bytes'
    assert observed['hasSaveAsOutput'] == (route == 'save-after-save-as'), (
        'A refused Save As creates no destination and a refused ordinary Save retains its folder'
    )


@pytest.mark.parametrize('shape', ['single', 'series'])
@pytest.mark.parametrize('mode', ['sequential', 'independent', 'joint'])
def test_scan_terminal_transfer_failure_keeps_the_published_outcome(
    tmp_path, scan_app_harness, shape, mode
):
    import edi  # noqa: PLC0415 - generate the private observations

    from tests.fixtures.joint_series import cases  # noqa: PLC0415

    control = cases.generated_series(
        tmp_path / 'control', edi, mode=mode, single=shape == 'single'
    )
    fault = shutil.copytree(control, tmp_path / 'fault')
    native = shutil.copytree(control, tmp_path / 'native') if mode == 'joint' else None
    healthy = scan_app_harness.invoke('scan-terminal-transfer', control, 'healthy', deadline=120)
    tested = scan_app_harness.invoke('scan-terminal-transfer', fault, 'fault', deadline=120)
    for observed in (healthy, tested):
        assert observed['transfers'] == 1, 'The test reaches one real terminal transfer'
        assert observed['pointTablePublished'], 'The transfer begins only after real publication'
        assert observed['bankTablePublished'] or shape == 'single', (
            'A multi-experiment transfer begins after both state tables are published'
        )
        assert observed['keptPublication'], (
            'The status handoff preserves all committed table bytes'
        )
    assert 'threw' not in tested, 'A transfer fault keeps the already committed fit outcome'
    assert healthy['outcome']['mode'] == mode, 'The healthy control exercises the declared scan'
    assert healthy['outcome']['iterations'] > 0, (
        'The control carries real fit work into its outcome'
    )
    assert healthy['outcome']['history'] > 0, 'The healthy fit records real accepted iterations'
    assert not healthy['outcome']['historyUnavailable'], 'A complete transfer carries real history'
    expected = {**healthy['outcome'], 'history': 0, 'historyUnavailable': True}
    if native is not None:
        # ADR-0154: a Joint fit is one fit of all its datasets, so it has no R factor of its own.
        reference = scan_app_harness.python_reference(native, terminal_rwp=True)
        assert reference['terminal_rwp'] is None and expected['rwp'] is None, (
            'The engine and the healthy Joint outcome both give no R factor for the whole series'
        )
    else:
        assert expected['rwp'] is not None and np.isfinite(expected['rwp']), (
            'The healthy control supplies a finite committed Rwp for a scan of single fits'
        )
    assert tested['outcome'] == expected, (
        'The fallback preserves committed status, mode, convergence, count and metrics'
    )
    assert 'edi.fit.transfer' in tested['warning'], 'The fit warns about the incomplete transfer'
    assert 'edi.fit.transfer' not in healthy['warning'], (
        'An ordinary transfer emits no fault warning'
    )


@pytest.mark.parametrize('route', ['copy', 'failed-stage', 'browser', 'changed-run'])
def test_save_keeps_the_open_scans_own_run_record_baseline(tmp_path, scan_app_harness, route):
    import edi  # noqa: PLC0415 - generate private scan data

    from tests.fixtures.joint_series import cases  # noqa: PLC0415

    root = cases.generated_series(tmp_path / 'scan', edi, mode='joint', varying=False)
    observed = scan_app_harness.invoke('scan-save-after-staging', root, route, deadline=120)
    if route == 'browser':
        for key in ('browser', 'secondBrowser'):
            assert key in observed, 'The native browser handoff must reach the Session'
            assert observed[key]['staged'], 'Browser Save stages the real fitted project'
            assert observed[key]['taken'], (
                'Acknowledged browser storage adopts its stage and leaves the next Save usable'
            )
    elif route == 'changed-run':
        assert 'first' in observed, 'The actor completes both native Save attempts'
        assert 'scan-run.json' in observed['first'], 'The first Save names the changed run record'
        assert observed['preserved'], 'A refused save leaves the external record in place'
        assert not observed['repeat'], 'The second Save accepts the re-read run record'
        assert observed['seconds'] == pytest.approx(12345.6789), (
            'The second Save keeps the changed timing after rewriting the other documents'
        )
    else:
        assert 'copied' in observed, 'The native actor finishes the staged Save Copy'
        assert observed['sourceStillOpen'], 'Save Copy leaves the original project open'
        if route == 'copy':
            assert observed['copied'] and observed['copyHasSummary'], (
                'Save Copy publishes its own complete scientific summary'
            )
        else:
            assert observed['enteredStaging'], (
                'The injected failure happens after Save admits staging'
            )
            assert not observed['copied'] and observed['error'], (
                'The foreign directory causes a real failure at archive publication'
            )
        assert not observed['repeat'], 'The original project remains directly saveable afterward'


@pytest.mark.parametrize('verbosity', ['compact', 'full'])
@pytest.mark.parametrize('mode', ['sequential', 'independent', 'joint'])
def test_native_cli_renders_a_scan_committed_before_a_transfer_fault(
    tmp_path, scan_app_harness, mode, verbosity
):
    source = corpus_case_dir('cosio-d20-scan-3f') / 'project'
    root = shutil.copytree(source, tmp_path / 'cli')
    declaration = root / 'analysis/analysis.edi'
    authored = declaration.read_text().replace(
        '_fitting_mode.type sequential', f'_fitting_mode.type {mode}'
    )
    authored = authored.replace('_minimizer.max_iterations 1000', '_minimizer.max_iterations 5')
    declaration.write_text(authored + '\n_minimizer.descent ladder\n')
    control = shutil.copytree(root, tmp_path / 'control')
    native = shutil.copytree(root, tmp_path / 'native') if mode == 'joint' else None
    command = [
        str(scan_app_harness.native_cli()),
        'fit',
    ]
    environment = {**os.environ, 'OMP_NUM_THREADS': '1'}
    environment.pop('EDI_TEST_FAIL_SCAN_TRANSFER', None)
    healthy = subprocess.run(
        [*command, str(control), '--report', 'machine', '--verbosity', 'compact'],
        env=environment,
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert healthy.returncode == 0, 'The healthy CLI renders the control: ' + healthy.stderr
    committed = dict(line.split('=', 1) for line in healthy.stdout.splitlines() if '=' in line)
    run = subprocess.run(
        [*command, str(root), '--report', 'machine', '--verbosity', verbosity],
        env={**environment, 'EDI_TEST_FAIL_SCAN_TRANSFER': '1'},
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    with (root / 'analysis/results.csv').open(newline='') as stream:
        published = {Path(row['file_path']).name for row in csv.DictReader(stream)}
    expected_points = {path.name for path in (source / 'experiments/d20_scan').glob('*.dat')}
    assert expected_points and published == expected_points, (
        'The real CLI publishes each measured corpus point before the transfer failure'
    )
    assert 'edi.fit.transfer' in run.stderr, 'The CLI warns about the observed transfer fault'
    assert run.returncode == 0, 'A published fit produces the actual CLI report: ' + run.stderr
    report = dict(line.split('=', 1) for line in run.stdout.splitlines() if '=' in line)
    assert report['record'] == 'fit', 'The terminal machine record remains a committed fit'
    assert report['mode'] == mode, 'The terminal record names the declared scan mode'
    assert report['descent'] == 'ladder', 'The terminal record preserves the declared descent'
    assert int(report['iterations']) > 0, 'The terminal record preserves real solver work'
    assert report['status'] == committed['status'], 'The terminal record preserves the fit status'
    assert not any(key.startswith('iter.') for key in report), (
        'The CLI fabricates no missing history'
    )
    if native is not None:
        # ADR-0154: a Joint fit is one fit of all its datasets, so it has no R factor of its own.
        assert (
            scan_app_harness.python_reference(native, terminal_rwp=True)['terminal_rwp'] is None
        ), 'The engine gives no R factor for a series'
        assert report.get('rwp') == committed.get('rwp'), (
            'The terminal record says the same as the healthy one about the absent Rwp'
        )
        return
    expected_rwp = float(committed['rwp'])
    assert np.isfinite(expected_rwp), 'The committed Rwp is measured'
    assert float(report['rwp']) == pytest.approx(expected_rwp, rel=1e-8, abs=0), (
        'The terminal record preserves the measured Rwp even without history'
    )


def test_scan_consumes_a_start_and_keeps_a_newer_same_value_edit(tmp_path, scan_app_harness):
    import edi  # noqa: PLC0415 - generate private scan data

    from tests.fixtures.joint_series import cases  # noqa: PLC0415

    root = cases.generated_series(
        tmp_path / 'edits', edi, mode='sequential', single=True, keys=cases.POINTS[:2]
    )
    observed = scan_app_harness.invoke('scan-same-value-reedit', root, deadline=120)
    assert 'newer' in observed, 'The actor completes both actual pending-start fits'
    assert observed['newer'], (
        'A same-value replacement keeps its newer identity across publication'
    )
    first, second = (f'{point}_b5.xy' for point in cases.POINTS[:2])
    assert observed['before'] == {first: 0.95, second: 0.95}, (
        'Both original edits reach the first real solver at their declared points'
    )
    previous = {
        Path(row['file_path']).name: float(row['zeta.linked_structure.phase.scale'])
        for row in csv.DictReader(io.StringIO(observed['results']))
    }
    assert previous[first] != 0.95, 'The first fit gives a distinct retained row start'
    assert observed['next'][first] == previous[first], (
        'The next fit starts from the published row after the prior edit was consumed'
    )
    assert {
        Path(row['file_path']).name
        for row in csv.DictReader(io.StringIO(observed['afterResults']))
    } == set(previous), 'The next fit publishes both measured points'
    assert observed['next'][second] == 0.95, 'The newer same-value edit still reaches the next fit'
