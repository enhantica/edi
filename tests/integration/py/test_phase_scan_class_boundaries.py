"""Free-set, terminal-state and recursive-save invariants from declared inputs."""

import csv

import edi as engine
import pytest

from tests.fixtures import phase_scan
from tests.fixtures.report_units.iucr_reference import rounded_pair
from tests.fixtures.scan_csv import CONDITION_COLUMNS, assert_two_phase_condition_suffix


def rows(path):
    with path.open(newline='') as stream:
        return list(csv.DictReader(stream))


def fit(project, **kwargs):
    return project.analysis.fit(on_scan_start=lambda _record: None, **kwargs)


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('background', ['line-segment', 'polynomial', 'chebyshev'])
def test_recorded_columns_equal_every_declared_free_category(tmp_path, mode, background):
    directory, expected = phase_scan.category_scan(tmp_path / 'scan', mode, background)
    project = engine.Project.load(directory)
    fit(project)
    result = rows(directory / 'analysis/results.csv')
    header = list(result[0])
    assert_two_phase_condition_suffix(header)
    actual = set(header[: header.index(CONDITION_COLUMNS[0])]) - {
        'file_path',
        'fit_result.reduced_chi_square',
        'fit_result.success',
        'fit_result.iterations',
    }
    assert actual == expected | {key + '.uncertainty' for key in expected}, (
        'Every declared active free category, including both texture fields per phase, '
        'has exactly one qualified value and uncertainty column'
    )
    template = [p.value for p in project.free_parameters]
    completions = []
    repeat = fit(project, on_file_complete=completions.append)
    current = rows(directory / 'analysis/results.csv')
    assert len(completions) == len(current) == len(result), (
        'A completed scan runs every phase-bearing dataset again'
    )
    assert list(current[0]) == header, 'The second generation retains the exact per-phase schema'
    assert [row['file_path'] for row in current] == [row['file_path'] for row in result], (
        'The second generation retains every point identity in order'
    )
    assert repeat.values, 'The new terminal fit provides its declared free result population'
    assert [p.value for p in project.free_parameters] == template, (
        'Refitting does not replace the project template free values'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_texture_only_scan_records_both_phase_rows(tmp_path, mode):
    directory, expected = phase_scan.category_scan(tmp_path / 'scan', mode, texture_only=True)
    fit(engine.Project.load(directory))
    recorded = rows(directory / 'analysis/results.csv')
    assert len(recorded) == 2, 'Texture-only free sets must reach both scan files'
    assert expected <= set(recorded[0]), 'Texture-only fits must record every active phase texture'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_failed_terminal_returns_same_state_as_completed_resume(tmp_path, mode):
    directory = phase_scan.materialize(tmp_path / 'scan', mode)
    (directory / 'experiments/scan/03.xy').unlink()
    project = engine.Project.load(directory)
    project.structures['alpha'].atom_sites[0].adp_iso.free = True
    completed = []
    template = [p.value for p in project.free_parameters]
    fit(project, should_cancel=lambda: len(completed) == 1, on_file_complete=completed.append)
    budget = project._minimizer_max_iterations
    project._minimizer_max_iterations = 1
    fresh = fit(project, on_file_complete=completed.append)
    recorded = rows(directory / 'analysis/results.csv')
    assert [row['fit_result.success'] for row in recorded] == ['True', 'False'], (
        'The terminal-state invariant needs a successful first point and an unsuccessful terminal'
    )
    assert (recorded[-1]['fit_result.iterations'], recorded[-1]['fit_result.termination']) == (
        '1',
        'max_iter_exhausted',
    ), 'The terminal solver runs its one step and exhausts the budget'
    assert len(completed) == 2 and not fresh.converged and fresh.values, (
        'The unsuccessful terminal emits its row and reports its actual fitted parameter state'
    )
    raw = dict(fresh.values)
    expected = {
        key: rounded_pair(value, fresh.uncertainty.get(key), 'iucr_99')[0]
        for key, value in raw.items()
    }
    csv_path = directory / 'analysis/results.csv'
    lines = csv_path.read_bytes().splitlines(keepends=True)
    retained = lines[0] + lines[-1]
    csv_path.write_bytes(retained)
    completions = []
    project._minimizer_max_iterations = budget
    resumed = fit(project, on_file_complete=completions.append)
    assert resumed.values == expected and not resumed.converged, (
        'Gap fill recovers the rounded values and failure status from the retained terminal row'
    )
    assert fresh.values == raw, 'Filling a gap preserves the earlier returned raw fit result'
    assert [p.value for p in project.free_parameters] == template, (
        'Both the unsuccessful scan and gap fill preserve the caller template values'
    )
    assert csv_path.read_bytes().startswith(retained), 'Gap fill retains the exact terminal row'
    assert len(completions) == 1, 'Gap fill fits only the missing point'


@pytest.mark.parametrize('root_data', [False, True])
@pytest.mark.parametrize('operation', ['same', 'nested', 'existing'])
def test_scan_save_excludes_its_own_destination_and_links_source(tmp_path, root_data, operation):
    directory = phase_scan.materialize(tmp_path / 'source')
    scan = directory / 'experiments/scan'
    if root_data:
        for path in scan.glob('*.xy'):
            path.rename(directory / path.name)
        scan = directory
        analysis = directory / 'analysis/analysis.edi'
        analysis.write_text(
            analysis.read_text().replace('data_dir experiments/scan', 'data_dir .')
        )
    originals = {
        path.name: (path.stat().st_dev, path.stat().st_ino, path.read_bytes())
        for path in scan.glob('*.xy')
    }
    project = engine.Project.load(directory)
    destination = directory if operation == 'same' else scan / 'saved'
    if operation == 'existing':
        destination.mkdir()
        sentinel = destination / 'obsolete'
        sentinel.write_bytes(b'not scan input')
        with pytest.raises(engine.IoError, match='choose a new name'):
            project.save_as(destination)
        assert list(destination.iterdir()) == [sentinel], (
            'A refused scan copy leaves the occupied directory intact'
        )
        assert sentinel.read_bytes() == b'not scan input', (
            'A refused scan copy keeps the bytes at the occupied name'
        )
        copied = scan
    else:
        if operation == 'same':
            project.save()
        else:
            project.save_as(destination)
        copied = destination if root_data else destination / 'experiments/scan'
    for name, expected in originals.items():
        path = copied / name
        assert (path.stat().st_dev, path.stat().st_ino, path.read_bytes()) == expected, (
            'Every unchanged scan dataset must retain its original inode and byte contents'
        )
    if operation != 'existing':
        assert not (copied / 'saved').exists(), (
            'A successful scan save must exclude its own destination from its payload'
        )
    assert not any('.tmp' in path.name for path in copied.iterdir()), (
        'An atomic scan save must never include its own staging directory'
    )


@pytest.mark.parametrize('folder', ['.', 'patterns'], ids=['project-folder', 'subfolder'])
def test_fitted_scan_saves_in_place_and_keeps_every_data_file(tmp_path, folder):
    directory = phase_scan.materialize(tmp_path / 'source')
    analysis = directory / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('data_dir experiments/scan', f'data_dir {folder}')
    )
    data = directory / folder
    data.mkdir(exist_ok=True)
    for path in (directory / 'experiments/scan').glob('*.xy'):
        # A measured file keeps its own spelling: here a comment and Windows line ends.
        text = '# measured\n' + path.read_text()
        (data / path.name).write_bytes(text.replace('\n', '\r\n').encode())
        path.unlink()
    originals = {path.name: path.read_bytes() for path in data.glob('*.xy')}
    assert len(originals) == len(phase_scan.COEFFICIENTS), 'Every scan point has its data file'
    project = engine.Project.load(directory)
    fit(project)
    results = (directory / 'analysis/results.csv').read_bytes()
    project._minimizer_max_iterations = 37
    project.save()
    assert {path.name: path.read_bytes() for path in data.glob('*.xy')} == originals, (
        'Saving a scan in place keeps the bytes of every data file'
    )
    assert (directory / 'analysis/results.csv').read_bytes() == results, (
        'Saving a scan in place keeps its results table'
    )
    reopened = engine.Project.load(directory)
    assert reopened._minimizer_max_iterations == 37, 'The save in place wrote the change'
    fit(reopened)
    assert {
        row['file_path'].rsplit('/', 1)[-1] for row in rows(directory / 'analysis/results.csv')
    } == set(originals), 'The saved project still finds every data file of its scan'


def test_scan_pattern_that_takes_the_project_file_too_saves_in_place(tmp_path):
    directory = phase_scan.materialize(tmp_path / 'source')
    project_file = directory / 'project.edi'
    project_file.write_text('_edi.schema_version 3\n_metadata.title before\n')
    analysis = directory / 'analysis/analysis.edi'
    analysis.write_text(
        analysis
        .read_text()
        .replace('data_dir experiments/scan', 'data_dir .')
        .replace('file_pattern *.xy', 'file_pattern *')
    )
    for path in (directory / 'experiments/scan').glob('*.xy'):
        path.rename(directory / path.name)
    originals = {path.name: path.read_bytes() for path in directory.glob('*.xy')}
    project = engine.Project.load(directory)
    project.metadata.title = 'after'
    project.save()
    assert {path.name: path.read_bytes() for path in directory.glob('*.xy')} == originals, (
        'Saving a scan whose pattern takes every file keeps the bytes of its data files'
    )
    assert engine.Project.load(directory).metadata.title == 'after', (
        'The project file holds the change, not a copy of the earlier one'
    )
