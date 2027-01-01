"""Noiseless inverse recovery uses frozen observations and authored parameter truth."""

import csv
import json
import os
import shutil
import subprocess
import sys
from decimal import Decimal
from pathlib import Path

import edi as engine
import pytest

from tests.fixtures.parametric_series import cases
from tests.system.py.test_cli_performance_options import executable as performance_executable

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/parametric_series'


def test_five_cubic_patterns_recover_shared_profile_and_local_parameters(tmp_path):
    truth = json.loads((FIXTURE / 'cubic-truth.json').read_text())
    root = tmp_path / 'series'
    shutil.copytree(FIXTURE / 'cubic', root)
    engine.Project.load(root).analysis.fit()
    rows = cases.rows(root)
    assert len(rows) == 5, 'Every frozen cubic pattern participates in the Joint scan solution'
    for index, row in enumerate(rows):
        values = {
            'phase.cell.length_a': truth['cell'][index],
            'phase.atom_site.A.adp_iso': truth['biso'][index],
            'zeta.linked_structure.phase.scale': truth['scale'][index],
            **{'zeta.instrument_profile.' + key: value for key, value in truth['profile'].items()},
        }
        for name, expected in values.items():
            assert float(row[name]) == pytest.approx(expected, rel=1e-6), (
                'The noiseless inverse fit recovers the authored shared and per-point truth'
            )


def published_value(row, name):
    """Return the value and its half-place rounding bound under the IUCr rule."""
    value = Decimal(row[name])
    uncertainty = Decimal(row[name + '.uncertainty'])
    if uncertainty.is_finite() and uncertainty > 0:
        exponent = min(value.as_tuple().exponent, uncertainty.as_tuple().exponent)
    elif value:
        exponent = value.adjusted() - 5
    else:
        return value, Decimal(0)
    return value, Decimal('0.5').scaleb(exponent)


SCAN_MODES = ('sequential', 'independent', 'joint')
POINT_FILES = tuple(f'p{index}.xy' for index in range(5))
FIT_COLUMNS = ('success', 'termination', 'iterations', 'reduced_chi_square')
SEED_COLUMNS = (
    'phase.cell.length_a',
    'phase.atom_site.A.adp_iso',
    'zeta.linked_structure.phase.scale',
)


def stage_scan_cubic(root, mode, pattern='p?.xy', *, shared_w=None, outlier=100):
    shutil.copytree(FIXTURE / 'cubic', root)
    analysis = root / 'analysis/analysis.edi'
    text = analysis.read_text().split('loop_', 1)[0]
    analysis.write_text(
        cases.replace_line(
            cases.replace_line(text, '_fitting_mode.type joint', '_fitting_mode.type ' + mode),
            '_sequential_fit.file_pattern p?.xy',
            '_sequential_fit.file_pattern ' + pattern,
        )
    )
    experiment = root / 'experiments/0_zeta.edi'
    w = '0.15' if shared_w is None else f'{shared_w}()'
    cases.set_cubic_widths(experiment, w)
    if shared_w is not None:
        cases.append_shared(root, ['zeta.instrument_profile.broad_gauss_w'])
    # Uncertainties that differ: one value in every row counts as not measured (ADR-0126).
    for path in (root / 'scan').glob('p?.xy'):
        points = [line.split()[:2] for line in path.read_text().splitlines()]
        path.write_text(
            ''.join(f'{x} {y} {1 + 0.25 * (index % 3)}\n' for index, (x, y) in enumerate(points))
        )
    poor_point = root / 'scan/p1.xy'
    lines = poor_point.read_text().splitlines()
    x, intensity, uncertainty = lines[8].split()
    lines[8] = f'{x} {float(intensity) + outlier} {uncertainty}'
    poor_point.write_text('\n'.join(lines) + '\n')
    return engine.Project.load(root)


def point_results(root):
    return {Path(row['file_path']).name: row for row in cases.rows(root)}


def template_documents(root):
    return {
        path.relative_to(root): path.read_bytes()
        for folder in ('experiments', 'structures')
        for path in (root / folder).glob('*.edi')
    }


@pytest.mark.parametrize('mode', SCAN_MODES)
def test_scan_fit_and_save_preserve_template(tmp_path, mode):
    root = tmp_path / 'scan'
    project = stage_scan_cubic(root, mode)
    project.save()
    original = template_documents(root)
    assert {path.parts[0] for path in original} == {'experiments', 'structures'}, (
        'The baseline Save writes both template documents before any fit'
    )
    cell = project.structures['phase'].cell.length_a
    original_cell = (cell.value, cell.free)
    project.analysis.fit()
    results = point_results(root)
    assert tuple(results) == POINT_FILES, 'The fit publishes all five owned point rows'
    assert any(
        abs(float(row[SEED_COLUMNS[0]]) - original_cell[0]) > 1e-6 for row in results.values()
    ), 'At least one fitted cell value differs from the template'
    cell = project.structures['phase'].cell.length_a
    live_unchanged = (cell.value, cell.free) == original_cell
    files_unchanged = template_documents(root) == original
    project.save()
    saved_unchanged = template_documents(root) == original
    assert (live_unchanged, files_unchanged, saved_unchanged) == (True, True, True), (
        'The scan preserves live values, leaves template files alone, and saves identical bytes'
    )


def fit_point_from_row(tmp_path, file, row):
    oracle_root = tmp_path / Path(file).stem
    oracle = stage_scan_cubic(oracle_root, 'independent', file)
    structure = oracle.structures['phase']
    experiment = oracle.experiments['zeta']
    parameters = (
        structure.cell.length_a,
        structure.atom_sites[0].adp_iso,
        experiment.linked_structures['phase'].scale,
    )
    for name, parameter in zip(SEED_COLUMNS, parameters, strict=True):
        parameter.value = float(row[name])
    oracle.analysis.fit()
    return point_results(oracle_root)[file]


@pytest.mark.parametrize('mode', SCAN_MODES)
def test_scan_refit_uses_only_each_files_latest_row(tmp_path, mode):
    root = tmp_path / 'scan'
    project = stage_scan_cubic(root, mode)
    project.analysis.fit()
    first = point_results(root)
    assert tuple(first) == POINT_FILES, 'The first run publishes a seed row for each file'
    assert float(first['p1.xy']['fit_result.reduced_chi_square']) > 1, (
        'The independently perturbed point remains a poor fit'
    )

    expected = {file: fit_point_from_row(tmp_path, file, row) for file, row in first.items()}

    completed = []
    project.analysis.fit(on_file_complete=completed.append)
    assert len(completed) == len(POINT_FILES), 'A second Fit actually processes every point again'
    actual = point_results(root)
    assert tuple(actual) == POINT_FILES, 'The second result generation preserves file identities'
    for file, row in actual.items():
        reference = expected[file]
        for field in FIT_COLUMNS:
            column = 'fit_result.' + field
            assert row[column] == reference[column], (
                'Each repeat fit matches the cold single-file solve seeded with its own row',
                file,
                field,
            )
        for name in SEED_COLUMNS:
            value, rounding = published_value(row, name)
            reference_value, reference_rounding = published_value(reference, name)
            tolerance = abs(reference_value) * Decimal('1e-6')
            assert abs(value - reference_value) <= rounding + reference_rounding + tolerance, (
                'Each repeated fit recovers the values from its own explicitly seeded reference',
                file,
                name,
            )


@pytest.mark.parametrize('mode', SCAN_MODES)
def test_scan_with_results_removed_replays_first_fit(tmp_path, mode):
    root = tmp_path / 'scan'
    project = stage_scan_cubic(root, mode)
    original_analysis = set((root / 'analysis').iterdir())
    project.analysis.fit()
    first = cases.rows(root)
    assert len(first) == len(POINT_FILES), 'The first fit establishes a complete result generation'
    for output in set((root / 'analysis').iterdir()) - original_analysis:
        if output.is_file() and output.suffix == '.csv':
            output.unlink()
    completed = []
    project.analysis.fit(on_file_complete=completed.append)
    assert len(completed) == len(POINT_FILES), 'Clearing result files makes every point fit anew'
    assert cases.rows(root) == first, (
        'Fitting again without saved results reproduces the first scan from the same live template'
    )


def test_parametric_refit_uses_the_common_value_and_each_points_row(tmp_path):
    root = tmp_path / 'scan'
    project = stage_scan_cubic(root, 'joint', shared_w='0.15')
    project.analysis.fit()
    first = point_results(root)
    shared_name = 'zeta.instrument_profile.broad_gauss_w'
    assert tuple(first) == POINT_FILES, 'The initial fit produces a row for each scanned point'
    common = first[POINT_FILES[0]][shared_name]
    assert {row[shared_name] for row in first.values()} == {common}, (
        'The first fit publishes one shared value for the whole scan'
    )

    reference_root = tmp_path / 'reference'
    stage_scan_cubic(reference_root, 'joint', shared_w='0.30')
    shutil.copy2(root / 'analysis/results.csv', reference_root / 'analysis/results.csv')
    engine.Project.load(reference_root).analysis.fit()

    completed = []
    project.analysis.fit(on_file_complete=completed.append)
    assert len(completed) == len(POINT_FILES), 'The shared repeat refits every point'
    assert point_results(root) == point_results(reference_root), (
        'Identical published row starts give the same repeat despite different shared templates'
    )
    cases.assert_no_persisted_starts(root)


def check_refit_against_explicit_seeds(root, reference, seeds):
    expected = {file: fit_point_from_row(reference, file, row) for file, row in seeds.items()}
    completed = []
    engine.Project.load(root).analysis.fit(on_file_complete=completed.append)
    assert len(completed) == len(POINT_FILES), 'A complete scan must refit every admitted point'
    actual = point_results(root)
    assert set(actual) == set(expected), 'The refit must retain each independent point identity'
    for file, row in actual.items():
        for name in SEED_COLUMNS:
            value, rounding = published_value(row, name)
            truth, truth_rounding = published_value(expected[file], name)
            assert abs(value - truth) <= rounding + truth_rounding + abs(truth) * Decimal(
                '1e-6'
            ), (
                'Refit must match the isolated solve from the selected explicit start',
                file,
                name,
            )
    return actual


@pytest.mark.parametrize('mode', SCAN_MODES)
def test_retired_saved_start_does_not_override_latest_row(tmp_path, mode):
    root = tmp_path / 'scan'
    project = stage_scan_cubic(root, mode)
    project.save()
    template = template_documents(root)
    project.analysis.fit()
    first = point_results(root)
    cases.append_retired_starts(
        root, 'p1.xy phase.cell.length_a 4.217 0123456789abcdef', with_over=True
    )
    engine.Project.load(root).save()
    cases.assert_no_persisted_starts(root)
    assert template_documents(root) == template, (
        'Dropping a retired start leaves the structure and experiment template intact'
    )
    second = check_refit_against_explicit_seeds(root, tmp_path / 'repeat', first)
    check_refit_against_explicit_seeds(root, tmp_path / 'second-repeat', second)
    cases.assert_no_persisted_starts(root)
    assert template_documents(root) == template, 'Repeated fits leave the template unchanged'


@pytest.mark.parametrize('mode', SCAN_MODES)
@pytest.mark.parametrize('with_over', [False, True], ids=['three-columns', 'with-over'])
def test_retired_start_without_a_result_row_leaves_template_seed(tmp_path, mode, with_over):
    root = tmp_path / 'scan'
    stage_scan_cubic(root, mode, 'p1.xy')
    row = 'p1.xy phase.cell.length_a 4.217'
    cases.append_retired_starts(root, row + (' none' if with_over else ''), with_over=with_over)
    engine.Project.load(root).save()
    cases.assert_no_persisted_starts(root)
    reference = stage_scan_cubic(tmp_path / 'reference', mode, 'p1.xy')
    reference.analysis.fit()
    engine.Project.load(root).analysis.fit()
    assert point_results(root) == point_results(tmp_path / 'reference'), (
        'Without a result row, a retired on-disk start must have no effect on the template fit'
    )
    cases.assert_no_persisted_starts(root)


def parallel_fit_rows(root):
    with (root / 'analysis/results.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    for row in rows:
        row['file_path'] = Path(row['file_path']).name
    return rows


def batch_start_events(trace, threads):
    starts = [
        event
        for event in map(json.loads, trace.read_text().splitlines())
        if event['kind'] == 'start'
    ]
    assert [Path(event['file']).name for event in starts] == list(POINT_FILES), (
        'The native observer receives each actual start in scan order'
    )
    effective_threads = min(threads, engine._visible_cpu_count())
    assert [event['threads'] for event in starts] == [effective_threads] * len(starts), (
        'Each start uses the requested threads up to the process CPU limit'
    )
    assert all(event['parallel'] == 1 for event in starts), (
        'The CLI leaves grouping to the stored batch width at both worker budgets'
    )
    return starts


def assert_batch_predecessors(rows, observed, batch, template_scale, predecessors):
    scale = 'zeta.linked_structure.phase.scale'
    seeds = {row: float(rows[row][scale]) for row in set(predecessors) - {None}}
    assert all(rows[row]['fit_result.success'] == 'True' for row in seeds), (
        'Each authored predecessor index points to a successful published fit'
    )
    assert all(abs(seed - template_scale) > 0.05 for seed in seeds.values()), (
        'Every tested predecessor gives a seed distinguishable from the template'
    )
    assert len({round(seed, 5) for seed in seeds.values()}) == len(seeds), (
        'The predecessor seeds can distinguish a handoff from the wrong point'
    )
    # Compare actual handoffs to published values at the authored predecessor indices.
    expected = [template_scale if row is None else seeds[row] for row in predecessors]
    for threads in (1, 4):
        starts = [event['values'][scale] for event in observed[batch, threads]]
        assert starts == pytest.approx(expected), (
            f'Every point uses its specified predecessor for batch {batch} at {threads} cores'
        )


def assert_published_start_cells(batch, chain, template_cell):
    assert batch[0] == chain[0] and chain[0]['fit_result.success'] == 'True', (
        'The first fitted CSV row must agree across both schedules and record a converged fit'
    )
    start_cell = 'start.phase.cell.length_a'
    assert all(Decimal(row[start_cell]) == template_cell for row in batch[:2]), (
        'The CSV records the authored cell for every member of the first batch'
    )
    assert Decimal(chain[0][start_cell]) == template_cell, (
        'The CSV records the authored cell for the first point of the chain'
    )
    fitted, rounding = published_value(chain[0], 'phase.cell.length_a')
    carried = Decimal(chain[1][start_cell])
    assert abs(fitted - template_cell) > rounding, (
        'The first fitted cell is distinguishable from the template at published precision'
    )
    assert carried != template_cell and abs(carried - fitted) <= rounding, (
        'The second chain row starts from the published first fitted cell'
    )


def add_pattern_scatter(pattern):
    scatter = Decimal('0.001')
    rows = (line.split() for line in pattern.read_text().splitlines())
    pattern.write_text(
        ''.join(
            f'{x} {Decimal(y) + (-1) ** index * scatter * Decimal(su)} {su}\n'
            for index, (x, y, su) in enumerate(rows)
        )
    )


def test_stored_sequential_batch_round_trips_through_python_and_cli(tmp_path):
    root = tmp_path / 'scan'
    # Keep enough published scale digits to compare with the observer's raw starts.
    project = stage_scan_cubic(root, 'sequential', outlier=1)
    template_scale = 1.8
    template_cell = Decimal('4.095')
    project.structures['phase'].cell.length_a.value = float(template_cell)
    project.experiments['zeta'].linked_structures['phase'].scale.value = template_scale
    # Each predecessor needs a converged fit. Exact residuals can exhaust polish at roundoff.
    for filename in POINT_FILES:
        add_pattern_scatter(root / 'scan' / filename)
    assert project.analysis.sequential_fit.parallel_fits == 1, (
        'An omitted Parallel fits setting means a pure chain'
    )
    project.analysis.sequential_fit.parallel_fits = 2
    project.save()
    assert (
        '_sequential_fit.parallel_fits 2'
        in (root / 'analysis/analysis.edi').read_text().splitlines()
    ), 'Python Save writes the chosen batch to analysis.edi'
    reopened = engine.Project.load(root)
    assert reopened.analysis.sequential_fit.parallel_fits == 2, (
        'A reopened Sequential project restores its saved numeric batch size'
    )

    default_cli = FIXTURE.parents[2] / 'build/ci/cli/easydiffraction'
    native = Path(os.environ.get('EDI_CLI_EXECUTABLE', default_cli))
    assert native.is_file(), 'The stored batch needs a real native Edi CLI'
    hosts = {'native': [str(native.resolve())], 'python': [sys.executable, '-m', 'edi']}
    observed = {}

    def fit_saved_batch(host, threads, batch, *, observe=False):
        target = tmp_path / f'{host}-{threads}-batch-{batch}'
        if observe:
            target = target.with_name(target.name + '-observed')
        command = hosts[host]
        environment = os.environ.copy()
        trace = None
        if observe:
            trace = target.with_suffix('.jsonl')
            command = [str(performance_executable(observer=True))]
            environment['EDI_CLI_PERFORMANCE_TRACE'] = str(trace)
        run = subprocess.run(
            [
                *command,
                'fit',
                str(root),
                '--output',
                str(target),
                '--threads',
                str(threads),
                '--verbosity',
                'off',
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=20,
            env=environment,
        )
        assert run.returncode == 0, (
            'The real CLI must fit the stored Sequential scan: ' + run.stderr
        )
        assert engine.Project.load(target).analysis.sequential_fit.parallel_fits == batch, (
            'Every CLI Save keeps the saved batch even when the run uses fewer cores'
        )
        rows = parallel_fit_rows(target)
        assert [row['file_path'] for row in rows] == list(POINT_FILES), (
            'Sequential results contain all five ordered points, including the final batch'
        )
        if trace is not None:
            observed[batch, threads] = batch_start_events(trace, threads)
        return rows

    # Exercise every budget through the number of scan points, including odd budgets.
    batch_two = {
        (host, threads): fit_saved_batch(host, threads, batch=2)
        for host in hosts
        for threads in range(1, len(POINT_FILES) + 1)
    }
    for threads in (1, 4):
        assert (
            fit_saved_batch('native', threads, batch=2, observe=True)
            == batch_two['native', threads]
        ), 'The start observer preserves the ordinary CLI results for a batch of two'
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        cases.replace_line(
            analysis.read_text(),
            '_sequential_fit.parallel_fits 2',
            '_sequential_fit.parallel_fits 1',
        )
    )
    assert engine.Project.load(root).analysis.sequential_fit.parallel_fits == 1, (
        'The explicit batch-one control reopens as a pure chain'
    )

    batch_one = {host: fit_saved_batch(host, 1, batch=1) for host in hosts}
    chain_at_four = fit_saved_batch('native', 4, batch=1)
    assert batch_one['native'] == batch_one['python'], (
        'The explicit one-core chain produces identical rows on both CLI hosts'
    )
    # The cores decide how long a scan takes, never its results (ADR-0116).
    for (host, threads), rows in batch_two.items():
        assert rows == batch_two['native', 2], (
            f'{host} with {threads} cores must match every row for the saved batch of two'
        )
    assert chain_at_four == batch_one['native'], (
        'The saved batch of one gives the same chain at both worker budgets'
    )
    for threads in (1, 4):
        assert fit_saved_batch('native', threads, batch=1, observe=True) == chain_at_four, (
            'The start observer preserves the ordinary CLI results for the pure chain'
        )
    assert_batch_predecessors(chain_at_four, observed, 1, template_scale, (None, 0, 1, 2, 3))
    assert_batch_predecessors(
        batch_two['native', 2], observed, 2, template_scale, (None, None, 1, 1, 3)
    )
    assert_published_start_cells(batch_two['native', 2], chain_at_four, template_cell)
