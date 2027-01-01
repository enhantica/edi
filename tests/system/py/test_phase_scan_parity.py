"""Real scan, single-fit parity and reopen workflow; retains the PR core cadence."""

from decimal import Decimal
from pathlib import Path

import edi as engine
import numpy as np
import pytest

from tests.fixtures import phase_scan
from tests.fixtures.joint_series.oracle import reported_pair
from tests.fixtures.multiphase import support
from tests.integration.py.test_phase_scan import csv_rows, scales


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('descent', [None, 'combined'], ids=['default', 'explicit-combined'])
def test_phase_scan_equals_single_fits_and_recovers_linear_coefficients(tmp_path, mode, descent):
    directory = phase_scan.materialize(tmp_path / 'scan', mode)
    project = engine.Project.load(directory)
    if descent is not None:
        project.analysis.descent = descent
    expected_descent = (
        'combined' if descent == 'combined' and mode == 'independent' else 'fast_descent'
    )
    events = []
    project._minimizer_chi_square_tolerance = project._minimizer_chi_square_tolerance or 1e-6
    project._minimizer_max_iterations = project._minimizer_max_iterations or 50
    project.analysis.fit(on_file_complete=events.append)
    rows = csv_rows(directory / 'analysis/results.csv')
    assert len(rows) == len(events) == 3, (
        'A two-phase scan must emit one durable row and event per file'
    )
    parameter_columns = [
        key for key in rows[0] if key.endswith('.scale') and not key.startswith('start.')
    ]
    assert len(parameter_columns) == len(set(parameter_columns)) == 2, (
        'Both free phase scales require distinct results columns'
    )
    assert all(key + '.uncertainty' in rows[0] for key in parameter_columns), (
        'Every free phase scale requires its own uncertainty column'
    )
    previous = [1.125, 0.875]
    for index, row in enumerate(rows):
        points = np.loadtxt(directory / f'experiments/scan/{index + 1:02d}.xy')
        start = previous if mode == 'sequential' else [1.125, 0.875]
        control = engine.Project.load(
            phase_scan.single(tmp_path / f'control-{index}', start, points[:, 1])
        )
        control.analysis.descent = expected_descent
        control._minimizer_chi_square_tolerance = control._minimizer_chi_square_tolerance or 1e-6
        control._minimizer_max_iterations = control._minimizer_max_iterations or 50
        outcome = control.analysis.fit()
        assert row['fit_result.descent'] == expected_descent, (
            'Only independent points with explicit Combined execute Combined'
        )
        assert outcome.converged and row['fit_result.success'] == 'True', (
            'Each scan file and its single multiphase control must converge'
        )
        actual = [
            float(row[next(key for key in parameter_columns if name in key)])
            for name in ('alpha', 'beta')
        ]
        np.testing.assert_allclose(
            actual,
            scales(control),
            rtol=2e-10,
            atol=1e-10,
            err_msg='Each scan fit must equal the single multiphase fit from its prescribed start',
        )
        np.testing.assert_allclose(
            actual,
            phase_scan.COEFFICIENTS[index],
            rtol=2e-7,
            atol=1e-9,
            err_msg='Distinct phase scales must recover the known linear '
            'coefficients of frozen basis inputs',
        )
        assert int(row['fit_result.iterations']) == outcome.iterations, (
            'Identical effective descent, starts and stop rules preserve exact iteration parity'
        )
        previous = scales(control)
    saved = tmp_path / 'reopened'
    project.save_as(saved)
    reopened = engine.Project.load(saved)
    assert scales(reopened) == scales(project), (
        'Reopening a fitted scan must retain both terminal phase scales'
    )
    assert csv_rows(saved / 'analysis/results.csv') == rows, (
        'Reopening must preserve every phase result column and row'
    )


def require_single_pattern_result(row, source, scratch, start, *, includes_negative):
    """Compare one scan row with a fit of the same points that reads no scan."""
    observations = np.loadtxt(source)
    x, y, su = observations[np.argsort(observations[:, 0])].T
    control = engine.Project.load(phase_scan.single(scratch, start, None))
    experiment = control.experiments[0]
    experiment.data = engine.PdCwlData(two_theta=x, intensity_meas=y, intensity_meas_su=su)
    control._minimizer_max_iterations = 40
    result = control.analysis.fit()
    assert result.converged and row['fit_result.success'] == 'True', (
        'The scan row and the single fit of its points must both converge'
    )
    calculated = np.asarray(experiment.data.intensity_calc)
    if includes_negative:  # the other files are exact, so their statistic is rounding alone
        chi_square = Decimal(str(np.sum(((calculated - y) / su) ** 2) / (len(y) - 2)))
        place = Decimal(1).scaleb(chi_square.adjusted() - 1)
        assert abs(Decimal(row['fit_result.reduced_chi_square']) - chi_square) <= place / 2, (
            'The printed statistic includes every measured point with its own uncertainty'
        )
        assert -7.25 in y and chi_square > 1, 'The negative measured point adds its residual'
    for phase in ('alpha', 'beta'):
        parameter = support.links(experiment)[phase].scale
        key = f'pattern.linked_structure.{phase}.scale'
        assert (float(row[key]), float(row[key + '.uncertainty'])) == reported_pair(
            parameter.value, parameter.uncertainty
        ), 'The row holds the scale and the uncertainty of the single fit'
    return scales(control)


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_negative_points_and_zero_files_preserve_successful_scan(tmp_path, mode):
    clean_dir = phase_scan.materialize(tmp_path / 'clean', mode)
    dirty_dir = phase_scan.materialize(tmp_path / 'dirty', mode, negative=True, zero=True)
    engine.Project.load(clean_dir).analysis.fit()
    events = []
    engine.Project.load(dirty_dir).analysis.fit(on_file_complete=events.append)
    clean = csv_rows(clean_dir / 'analysis/results.csv')
    dirty = csv_rows(dirty_dir / 'analysis/results.csv')
    assert [row['file_path'] for row in dirty] == [row['file_path'] for row in clean], (
        'The file of zeros adds no row and the scan goes on through the three real files'
    )
    assert len(events) == 3, 'Each fitted file sends one event and the file of zeros none'
    assert dirty[0] == clean[0], 'The first row is unchanged before the negative point'
    if mode == 'independent':
        assert dirty[-1] == clean[-1], 'An independent last fit cannot inherit the earlier change'
    start = [1.125, 0.875]
    for index, row in enumerate(dirty):
        fitted = require_single_pattern_result(
            row,
            dirty_dir / row['file_path'],
            tmp_path / f'control-{index}',
            start,
            includes_negative=index == 1,
        )
        if mode == 'sequential':
            start = fitted
    zero_rows = np.loadtxt(dirty_dir / 'experiments/scan/02a.xy')
    assert not np.any(zero_rows[:, 1]), 'The skipped file contains only zero intensities'
    notes = csv_rows(dirty_dir / 'analysis/scan-notes.csv')
    assert {Path(row['file_path']).name: row['skipped_dataset'] for row in notes} == {
        '02a.xy': 'True'
    }, 'A negative point with an uncertainty is fitted; only the file of zeros has a note'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('uncertainty', ['', '0'], ids=['missing', 'zero'])
def test_a_negative_point_without_an_uncertainty_is_left_out_and_noted(
    tmp_path, mode, uncertainty
):
    clean_dir = phase_scan.materialize(tmp_path / 'clean', mode)
    dirty_dir = phase_scan.materialize(tmp_path / 'dirty', mode, negative=uncertainty)
    engine.Project.load(clean_dir).analysis.fit()
    engine.Project.load(dirty_dir).analysis.fit()
    assert csv_rows(dirty_dir / 'analysis/results.csv') == csv_rows(
        clean_dir / 'analysis/results.csv'
    ), 'A negative point that nothing weighs takes no part in any fit'
    notes = csv_rows(dirty_dir / 'analysis/scan-notes.csv')
    assert {
        Path(row['file_path']).name: (row['negative_points'], row['skipped_dataset'])
        for row in notes
    } == {'02.xy': ('1', 'False')}, 'The one negative point written into the second file is noted'
