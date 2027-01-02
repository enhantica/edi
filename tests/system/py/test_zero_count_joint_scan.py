"""A joint scan leaves out a position with nothing to fit, says so, and fits the others."""

import csv
from pathlib import Path

import edi
import pytest

from tests.fixtures import phase_scan
from tests.fixtures.joint_series import cases as joint_series


def rows(path):
    if not path.is_file():
        return []
    with path.open(newline='') as source:
        return list(csv.DictReader(source))


def joint_scan(root, zero=None, uncertainty='0'):
    """Three positions of two patterns, fitted jointly; one pattern of `zero` holds only zeros."""
    directory = joint_series.generated_series(root, edi, mode='joint')
    if zero is not None:
        file = directory / 'scan' / f'{zero}_b5.xy'
        # The line a copied GSAS file has: its uncertainties are the measured ones, a zero too.
        file.write_text(
            '# uncertainties: exact\n'
            + ''.join(f'{x:.17g} 0 {uncertainty}\n' for x in joint_series.GRID)
        )
    return directory


def joint_rows(directory):
    """The results of the positions and their patterns, without the size and time of the files."""
    return [
        {name: value for name, value in row.items() if name not in {'file_size', 'file_modified'}}
        for table in ('results.csv', 'results_experiments.csv')
        for row in rows(directory / 'analysis' / table)
    ]


def skipped_position(directory, position, reason):
    """Both files of the position are listed with the reason, and no other file."""
    notes = [
        row
        for row in rows(directory / 'analysis/scan-notes.csv')
        if row['skipped_dataset'] == 'True'
    ]
    assert {Path(row['file_path']).name for row in notes} == {
        f'{position}_b5.xy',
        f'{position}_b1.xy',
    }, 'The files of the skipped position are listed, and no other'
    assert {row['refusal'] for row in notes} == {
        f"point '{position}' skipped: '{position}_b5.xy' has {reason}"
    }, 'The notes name the position, the file and the reason'


@pytest.mark.parametrize('zero', joint_series.POINTS)
def test_a_joint_scan_skips_a_position_with_a_file_of_zeros(tmp_path, zero):
    fitted = {}
    for uncertainty in ('0', '1'):
        directory = joint_scan(tmp_path / uncertainty, zero, uncertainty)
        edi.Project.load(directory).analysis.fit()
        skipped_position(directory, zero, 'no intensity above zero')
        fitted[uncertainty] = joint_rows(directory)
    assert [row['point'] for row in fitted['0'] if 'experiment' not in row] == [
        point for point in joint_series.POINTS if point != zero
    ], 'The other positions are fitted'
    assert fitted['0'] == fitted['1'], 'The uncertainty of the zeros changes no result'


@pytest.mark.parametrize('stopped', ['joint', 'sequential'])
def test_a_stopped_scan_goes_on_in_joint_past_a_file_of_zeros(tmp_path, stopped):
    zero, *others = joint_series.POINTS
    directory = joint_scan(tmp_path / 'scan', zero)
    project = edi.Project.load(directory)
    project.analysis.fitting_mode = stopped
    done = []
    # A joint fit has no position finished before it ends; it is stopped at its first step.
    project.analysis.fit(
        on_file_complete=lambda *row: done.append(row),
        should_cancel=lambda: stopped == 'joint' or bool(done),
    )
    project.save()
    before = [row['point'] for row in rows(directory / 'analysis/results.csv')]
    assert before == ([] if stopped == 'joint' else others[:1]), 'The scan is stopped on its way'
    project = edi.Project.load(directory)
    project.analysis.fitting_mode = 'joint'
    project.analysis.fit()
    skipped_position(directory, zero, 'no intensity above zero')
    assert [row['point'] for row in rows(directory / 'analysis/results.csv')] == others, (
        'The scan goes on and fits every other position once'
    )


def below_30(path):
    """Keep only the points of a file under 30 degrees."""
    lines = path.read_text().splitlines(keepends=True)
    path.write_text(''.join(line for line in lines if float(line.split()[0]) < 30))


def ends_of(path):
    points = [float(line.split()[0]) for line in path.read_text().splitlines()]
    return points[0] - 1, points[-1] + 1


def exclude(experiment, start, end):
    region = (
        'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        f'1 {start:g} {end:g}\n\n'
    )
    text = experiment.read_text()
    assert text.count('loop_\n_data.two_theta') == 1, 'The pattern has one measured table'
    experiment.write_text(
        text.replace('loop_\n_data.two_theta', region + 'loop_\n_data.two_theta')
    )


@pytest.mark.parametrize('mode', ['joint', 'sequential'])
def test_a_scan_skips_a_position_its_excluded_regions_leave_empty(tmp_path, mode):
    first, *others = joint_series.POINTS
    directory = joint_scan(tmp_path / 'scan')
    below_30(directory / 'scan' / f'{first}_b5.xy')
    exclude(directory / 'experiments/0_zeta.edi', 0, 30)
    project = edi.Project.load(directory)
    project.analysis.fitting_mode = mode
    project.analysis.fit()
    skipped_position(directory, first, 'no measured point outside the excluded regions')
    assert [row['point'] for row in rows(directory / 'analysis/results.csv')] == others, (
        'The positions with points outside the region are fitted'
    )


def test_a_fitted_file_that_a_region_empties_later_keeps_its_results(tmp_path):
    first, *_ = joint_series.POINTS
    directory = joint_scan(tmp_path / 'scan')
    below_30(directory / 'scan' / f'{first}_b5.xy')
    edi.Project.load(directory).analysis.fit()
    before = joint_rows(directory)
    assert first in {row['point'] for row in before}, 'The position is fitted without a region'
    exclude(directory / 'experiments/0_zeta.edi', 0, 30)
    project = edi.Project.load(directory)
    with pytest.raises(ValueError, match='Reset fits') as refusal:
        project.analysis.fit()
    assert f'{first}_b5.xy' in str(refusal.value), 'The refusal names the file that is empty now'
    assert 'excluded regions' in str(refusal.value), 'It gives the reason'
    assert joint_rows(directory) == before, 'The results of the earlier fit stay'


def test_a_scan_of_one_pattern_that_a_region_empties_later_says_the_same(tmp_path):
    directory = phase_scan.materialize(tmp_path / 'scan', 'joint')
    edi.Project.load(directory).analysis.fit()
    table = directory / 'analysis/results.csv'
    before = table.read_bytes()
    first = directory / 'experiments/scan/01.xy'
    (experiment,) = (directory / 'experiments').glob('*.edi')
    exclude(experiment, *ends_of(first))
    with pytest.raises(ValueError, match='Reset fits') as refusal:
        edi.Project.load(directory).analysis.fit()
    assert '.xy' in str(refusal.value), 'The refusal names a file that is empty now'
    assert 'excluded regions' in str(refusal.value), 'It gives the reason'
    assert table.read_bytes() == before, 'The results of the earlier fit stay'
