"""Scan equivalence, linear scale recovery and unchanged-data persistence."""

import csv
import re
import warnings
from pathlib import Path

import edi as engine
import pytest

from tests.fixtures import phase_scan
from tests.fixtures.multiphase import support


def csv_rows(path):
    with path.open(newline='') as stream:
        return list(csv.DictReader(stream))


def scales(project):
    return [support.links(project.experiments[0])[name].scale.value for name in ('alpha', 'beta')]


@pytest.mark.parametrize('operation', ['save', 'save_as'])
def test_scan_save_reuses_unchanged_data_inodes(tmp_path, operation):
    directory = phase_scan.materialize(tmp_path / 'input')
    sources = {
        path.name: (
            path.stat().st_dev,
            path.stat().st_ino,
            path.read_bytes(),
            path.stat().st_mtime_ns,
        )
        for path in (directory / 'experiments/scan').glob('*.xy')
    }
    project = engine.Project.load(directory)
    for index in range(2):
        destination = directory if operation == 'save' else tmp_path / f'saved-{index}'
        if operation == 'save':
            project.save()
        else:
            project.save_as(destination)
        for name, before in sources.items():
            path = destination / 'experiments/scan' / name
            assert (
                path.stat().st_dev,
                path.stat().st_ino,
                path.read_bytes(),
                path.stat().st_mtime_ns,
            ) == before, (
                'Atomic scan saves on one filesystem must reuse the '
                'unchanged data rather than copy or rewrite it'
            )
        project = engine.Project.load(destination)


def add_errors(directory):
    """Move every intensity by one hundredth, up and down in turn, as if it had been measured."""
    for path in (directory / 'experiments/scan').glob('*.xy'):
        rows = [line.split() for line in path.read_text().splitlines()]
        path.write_text(
            ''.join(
                f'{x} {float(y) + 0.01 * (-1) ** (i // 2):.17g} {su}\n'
                for i, (x, y, su) in enumerate(rows)
            )
        )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_failure_after_solver_step_is_recorded_and_scan_continues(tmp_path, mode):
    # The final pattern starts at its answer. In Sequential it is the first pattern again, and in
    # Independent the template has its answer. The middle pattern needs more than one step.
    # The intensities have errors. Without them the misfit at the answer is only rounding, and
    # rounding decides whether the fit takes one more step.
    final = phase_scan.COEFFICIENTS[0 if mode == 'sequential' else 2]
    coefficients = [*phase_scan.COEFFICIENTS[:2], final]

    def scan(name, answer=None):
        directory = phase_scan.materialize(tmp_path / name, mode, coefficients=coefficients)
        add_errors(directory)
        # The scan goes on from the rounded values of its table, each up to a twentieth of its
        # uncertainty off. Taking the rounding of three values back lowers the misfit of the six
        # points by up to 3 * 0.05**2 / 3, or 0.25 percent. That must count as no progress.
        analysis = directory / 'analysis/analysis.edi'
        text = analysis.read_text()
        assert text.count('tolerance 1e-10') == 1, 'The settings hold the tolerance once'
        analysis.write_text(text.replace('tolerance 1e-10', 'tolerance 1e-2'))
        project = engine.Project.load(directory)
        adp = project.structures['alpha'].atom_sites[0].adp_iso
        adp.free = True
        if mode == 'independent' and answer is not None:
            *phases, adp.value = answer
            for link, value in zip(('alpha', 'beta'), phases, strict=True):
                support.links(project.experiments[0])[link].scale.value = value
        return directory, project

    answer = None
    if mode == 'independent':
        directory, project = scan('answer')
        project.analysis.fit()
        last = csv_rows(directory / 'analysis/results.csv')[-1]
        answer = [
            next(float(value) for key, value in last.items() if key.endswith(end))
            for end in ('.alpha.scale', '.beta.scale', '.adp_iso')
        ]
    directory, project = scan('scan', answer)
    completed = []
    project.analysis.fit(
        should_cancel=lambda: len(completed) == 1, on_file_complete=completed.append
    )
    path = directory / 'analysis/results.csv'
    assert [row['fit_result.success'] for row in csv_rows(path)] == ['True'], (
        'The normal fit publishes the successful first point before the bounded continuation'
    )
    project._minimizer_max_iterations = 1
    project.analysis.fit(on_scan_start=lambda _: None, on_file_complete=completed.append)
    rows = csv_rows(path)
    assert [row['fit_result.success'] for row in rows] == ['True', 'False', 'True'], (
        'A genuine solver-budget failure must produce a failed row and continue the scan'
    )
    assert (
        rows[1]['fit_result.iterations'],
        rows[1]['fit_result.max_iterations'],
        rows[1]['fit_result.termination'],
    ) == ('1', '1', 'max_iter_exhausted'), (
        'The middle point takes a real solver step and exhausts its declared budget'
    )
    assert len(completed) == 3, (
        'Every completed or failed fitted file must deliver its row to scan consumers'
    )
    clean_root, expected = scan('clean', answer)
    (clean_root / 'experiments/scan/02.xy').unlink()
    expected.analysis.fit()
    clean = csv_rows(clean_root / 'analysis/results.csv')
    for key, value in rows[2].items():
        if key.endswith(('.scale', '.adp_iso')):
            wanted = clean[-1][key]
            if mode == 'sequential' and key.startswith('start.'):
                wanted = rows[0][key.removeprefix('start.')]
            assert float(value) == pytest.approx(float(wanted), rel=2e-8, abs=2e-8), (
                'The next file must resume from the last successful state or independent template'
            )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('terminal', [False, True], ids=['middle', 'terminal'])
def test_iteration_callback_error_stops_scan_and_retains_published_rows(tmp_path, mode, terminal):
    directory = phase_scan.materialize(tmp_path / 'scan', mode)
    if terminal:
        (directory / 'experiments/scan/03.xy').unlink()
    project = engine.Project.load(directory)
    project.structures['alpha'].atom_sites[0].adp_iso.free = True
    path = directory / 'analysis/results.csv'
    completed = []
    retained = None
    failure_steps = []
    message = 'Authored failure inside the iteration subscriber'

    def complete(row):
        nonlocal retained
        completed.append(row)
        if len(completed) == 1:
            retained = path.read_bytes()

    def fail_iteration(record):
        if completed:
            failure_steps.append(record.iteration)
            raise ValueError(message)

    with pytest.raises(ValueError, match=message):
        project.analysis.fit(
            on_iteration=fail_iteration, on_scan_start=lambda _: None, on_file_complete=complete
        )
    assert len(failure_steps) == 1 and failure_steps[0] > 0, (
        'The caller receives the error from a real solver iteration after the predecessor'
    )
    assert retained is not None and len(completed) == 1, (
        'Only the successful predecessor sends a completion before the callback error'
    )
    assert path.read_bytes() == retained, 'The successful predecessor stays byte-identical'
    assert [row['fit_result.success'] for row in csv_rows(path)] == ['True'], (
        'The callback error adds neither a failed point nor any later fit'
    )
    assert not (directory / 'analysis/scan-notes.csv').exists(), (
        'The callback error must not be attributed to unusable scan data'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_file_refused_before_solver_is_skipped_with_its_cause(tmp_path, mode):
    directory = phase_scan.materialize(tmp_path / 'scan', mode)
    bad = directory / 'experiments/scan/02.xy'
    bad.write_text('No measured numeric rows\n')
    completed = []
    engine.Project.load(directory).analysis.fit(on_file_complete=completed.append)
    rows = csv_rows(directory / 'analysis/results.csv')
    assert [Path(row['file_path']).name for row in rows] == ['01.xy', '03.xy'], (
        'A file refused before its first step has no result row and the scan goes on after it'
    )
    assert [row['fit_result.success'] for row in rows] == ['True', 'True'], (
        'The files before and after the refused one are fitted'
    )
    assert len(completed) == 2, 'A refused file sends no completion of its own'
    [note] = csv_rows(directory / 'analysis/scan-notes.csv')
    assert Path(note['file_path']).name == '02.xy' and note['skipped_dataset'] == 'True', (
        'The notes name the refused file, and no other, as skipped'
    )
    assert 'no numeric data rows' in note['refusal'], 'The note gives the cause of the refusal'


@pytest.mark.parametrize('geometry', ['single', 'phase_sum', 'scan'])
def test_fit_from_fitted_start_keeps_dependent_in_range(tmp_path, geometry, capfd):
    project = phase_scan.bounded_start(tmp_path / 'start', geometry, engine)
    first = project.analysis.fit()
    assert first.converged, 'The bounded-trial control must begin from a successful fitted state'
    saved = tmp_path / 'fitted'
    project.save_as(saved)
    for path in (saved / 'experiments').glob('*.edi'):
        prefix = path.read_text().split('loop_\n_data.two_theta')[0]
        path.write_text(
            prefix
            + 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
            + ''.join(f'{40 + i} 1 1\n' for i in range(8))
        )
    if geometry == 'scan':
        scan = saved / 'experiments/scan'
        scan.mkdir()
        for name, value in [('01.xy', 4), ('02.xy', 1)]:
            (scan / name).write_text(''.join(f'{40 + i} {value} 1\n' for i in range(8)))
        analysis = saved / 'analysis/analysis.edi'
        analysis.write_text(
            analysis.read_text().replace(
                '_fitting_mode.type single', '_fitting_mode.type sequential'
            )
            + '\n_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.xy\n'
        )
    project = engine.Project.load(saved)
    capfd.readouterr()
    with warnings.catch_warnings(record=True) as notices:
        warnings.simplefilter('always')
        outcome = project.analysis.fit()
    diagnostics = capfd.readouterr().err + '\n'.join(str(item.message) for item in notices)
    assert outcome.converged, (
        'A constrained fit from a fitted start must keep finite out-of-range dependents and finish'
    )
    assert 'crysta.domain.constraint_range' in diagnostics, (
        'A finite dependent outside its range must emit the stable range-warning code'
    )
    parent = project.experiments['bank'].background_terms[0].coef.value
    if geometry == 'scan':
        assert parent == pytest.approx(4, abs=2e-6), (
            'A scan fit leaves the fitted template value in its experiment model'
        )
        results = csv_rows(saved / 'analysis/results.csv')
        assert [
            (row['file_path'].rsplit('/', 1)[-1], row['fit_result.success']) for row in results
        ] == [('01.xy', 'True'), ('02.xy', 'True')], (
            'The constrained scan must publish both successful measured points'
        )
        assert [float(row['bank.background.base.coef']) for row in results] == pytest.approx(
            [4, 1], abs=2e-6
        ), 'Each published point reaches the mean of its own constant observations'
        for name, expected in (('phase', -1), ('other', -2)):
            parameter = re.escape(name + '.atom_site.A.adp_iso')
            values = re.findall(
                rf"'{parameter}' the value ([^,]+), outside its range", diagnostics
            )
            assert any(float(value) == pytest.approx(expected, abs=2e-6) for value in values), (
                'The measured scan reports the actual negative value prescribed by each relation'
            )
        return
    assert parent == pytest.approx(1, abs=2e-6), (
        'Constant observations of one have optimum a=1 even when its dependent leaves its range'
    )
    for name in ('phase',) if geometry == 'single' else ('phase', 'other'):
        dependent = project.structures[name].atom_sites[0].adp_iso.value
        expected = parent - 2 if name == 'phase' else 2 * parent - 4
        assert dependent == pytest.approx(expected, abs=2e-6) and dependent < 0, (
            'Every phase must keep the finite negative value prescribed by its relation'
        )


def test_joint_mode_over_declared_scan_writes_every_point(tmp_path):
    directory = phase_scan.materialize(tmp_path / 'scan', 'joint')
    engine.Project.load(directory).analysis.fit()
    inputs = sorted(path.name for path in (directory / 'experiments/scan').glob('*.xy'))
    rows = (directory / 'analysis/results.csv').read_text().splitlines()
    published = csv.DictReader(line for line in rows if not line.startswith('#'))
    assert [row['file_path'].rsplit('/', 1)[-1] for row in published] == inputs, (
        'Joint mode over a declared scan publishes one row per measured pattern'
    )
