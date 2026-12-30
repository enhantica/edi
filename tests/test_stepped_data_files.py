# SPDX-License-Identifier: BSD-3-Clause
"""A file of a start, step and end followed by its intensities, FullProf's Ins=0 (ADR-0141).

Every x is worked out by hand from the first line, and every uncertainty is the square root of the
counts.
"""

from __future__ import annotations

import contextlib
import csv
import shutil
from pathlib import Path

import edi
import pytest

ROOTS = [float(9 + i % 11) for i in range(241)]
COUNTS = [r * r for r in ROOTS]
X = [20.0 + 0.5 * i for i in range(241)]
FIRST = '20.00 0.500 140.00\n'


def _load(path: Path, beam_mode: str = 'constant wavelength') -> edi.BraggPdExperiment:
    return edi.ExperimentFactory.from_data_path(
        name='lab', data_path=path, beam_mode=beam_mode, radiation_probe='neutron'
    )


def _file(tmp_path: Path, text: str, name: str = 'sample.dat') -> Path:
    path = tmp_path / name
    path.write_text(text)
    return path


def _rows(counts: list[float], each: int, end: str = '\n') -> str:
    rows = [counts[i : i + each] for i in range(0, len(counts), each)]
    return ''.join(' '.join(f'{c:8.0f}.' for c in row) + end for row in rows)


@pytest.mark.parametrize(('each', 'end'), [(1, '\n'), (1, '\n\n'), (10, '\n'), (4, '\r\n')])
def test_intensities_are_placed_from_the_first_line(tmp_path: Path, each: int, end: str) -> None:
    data = _load(_file(tmp_path, '# counts\n' + FIRST + _rows(COUNTS, each, end))).data
    assert list(data.two_theta) == X
    assert list(data.intensity_meas) == COUNTS
    assert list(data.intensity_meas_su) == ROOTS


def test_a_time_of_flight_pattern_is_read_too(tmp_path: Path) -> None:
    data = _load(_file(tmp_path, FIRST + _rows(COUNTS, 1)), 'time-of-flight').data
    assert list(data.time_of_flight) == X


@pytest.mark.parametrize('counts', [COUNTS[:-1], [*COUNTS, 5.0]], ids=['fewer', 'more'])
def test_another_number_of_intensities_is_no_such_file(
    tmp_path: Path, counts: list[float]
) -> None:
    path = _file(tmp_path, FIRST + _rows(counts, 1))
    with pytest.warns(match=f'{len(counts) + 1} lines, 1 point read'):
        data = _load(path).data
    assert list(data.two_theta) == [20.0]


def test_intensities_packed_like_columns_stay_columns(tmp_path: Path) -> None:
    # As in every earlier version: nothing in such a file tells the two apart.
    counts = COUNTS[:240]
    data = _load(_file(tmp_path, '20.00 0.500 139.50\n' + _rows(counts, 3))).data
    assert set(data.two_theta) == {20.0, *counts[::3]}
    with pytest.raises(edi.IoError, match='a field of this row is empty'):
        _load(_file(tmp_path, '20.00 0.500 139.50\n' + _rows(counts, 2)))


@pytest.mark.parametrize(
    'text', ['1 1 5\n81 100 121 144\n2 4 2\n', '0.5 0.01 0.9\n' + '7 7 7 7\n' * 30 + '2 4 2\n']
)
def test_points_between_other_lines_stay_points(tmp_path: Path, text: str) -> None:
    rows = [r for line in text.splitlines() if len(r := [float(v) for v in line.split()]) == 3]
    data = _load(_file(tmp_path, text)).data
    assert list(data.two_theta) == [r[0] for r in rows]
    assert list(data.intensity_meas) == [r[1] for r in rows]


def test_columns_whose_first_row_looks_like_a_start_and_step_stay_columns(tmp_path: Path) -> None:
    # Its first row could be a start of 0.5, a step of 0.01 and an end of 0.9.
    data = _load(_file(tmp_path, '0.5 0.01 0.9\n0.6 0.02 0.8\n0.7 0.03 0.7\n')).data
    assert list(data.two_theta) == [0.5, 0.6, 0.7]
    assert list(data.intensity_meas) == [0.01, 0.02, 0.03]
    assert list(data.intensity_meas_su) == [0.9, 0.8, 0.7]


def test_reflections_under_a_title_of_three_numbers_stay_reflections(tmp_path: Path) -> None:
    experiment = edi.ExperimentFactory.from_data_path(
        name='x',
        data_path=_file(tmp_path, '4.0 0.1 90.0\n1 0 0 12.0 3.0\n', 'a.hkl'),
        sample_form='single crystal',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
    )
    assert list(experiment.refln.intensity_meas) == [12.0]


@pytest.mark.parametrize(
    'text',
    [
        FIRST + _rows(COUNTS[:50], 5) + '! half way\n' + _rows(COUNTS[50:], 10),
        'title of the run\n' + FIRST + _rows(COUNTS, 10),
        '\n' * 9 + FIRST + _rows(COUNTS, 10),
    ],
    ids=['comment among the intensities', 'title', 'blank lines'],
)
def test_comments_and_a_title_do_not_hide_the_pattern(tmp_path: Path, text: str) -> None:
    data = _load(_file(tmp_path, text)).data
    assert list(data.two_theta) == X
    assert list(data.intensity_meas) == COUNTS


@pytest.mark.parametrize('points', [1, 2])
@pytest.mark.parametrize('line', ['1 2 3 4 5', '# remark'])
def test_a_long_file_with_hardly_a_point_is_read_and_said(
    tmp_path: Path, points: int, line: str
) -> None:
    rows = ''.join(f'{10 + i} 100 10\n' for i in range(points))
    path = _file(tmp_path, 'title of the run\n' + rows + f'{line}\n' * 30)
    with pytest.warns(match=f'{points + 31} lines, {points} point'):
        data = _load(path).data
    assert len(data.two_theta) == points


def test_two_points_under_a_short_heading_are_read(tmp_path: Path) -> None:
    data = _load(_file(tmp_path, '# x y su\n10 100 10\n11 121 11\n')).data
    assert list(data.two_theta) == [10.0, 11.0]


SCAN = Path(__file__).resolve().parent / 'fixtures/scan_template/project'
CUBIC = Path(__file__).resolve().parent / 'fixtures/parametric_series/cubic'


@pytest.fixture
def scan(tmp_path: Path) -> Path:
    shutil.copytree(SCAN, tmp_path / 'project')
    return tmp_path / 'project'


def _members(root: Path) -> list[Path]:
    return sorted((root / 'experiments/d20_scan').iterdir())


def test_a_scan_reads_its_files_the_same(scan: Path) -> None:
    for path in _members(scan):
        rows = [r for line in path.read_text().splitlines() if len(r := line.split()) == 3]
        rows = [[float(v) for v in r] for r in rows if r[0][0].isdigit()]
        kept = [line for line in path.read_text().splitlines() if line.startswith('TEMP')]
        step = rows[1][0] - rows[0][0]
        grid = f'{rows[0][0]} {step:.6f} {rows[0][0] + (len(rows) - 1) * step:.6f}\n'
        path.write_text(
            '\n'.join(kept) + '\n' + grid + ''.join(f'{max(r[1], 1):.1f}\n' for r in rows)
        )
        points = len(rows)
    project = edi.Project.load(scan)
    project.fit_sequential()
    with (scan / 'analysis/results.csv').open(encoding='utf-8') as table:
        fitted = list(csv.DictReader(table))
    assert len(fitted) == len(_members(scan))
    assert all(float(row['fit_result.reduced_chi_square']) > 0 for row in fitted)
    assert points > 20


@pytest.mark.parametrize('mode', ['sequential', 'joint'])
def test_every_scan_says_a_file_of_hardly_a_point(tmp_path: Path, mode: str, capfd) -> None:
    root = shutil.copytree(CUBIC, tmp_path / 'project')
    path = root / 'scan/p2.xy'
    path.write_text('\n'.join([*path.read_text().splitlines()[:2], *(['# remark'] * 30)]) + '\n')
    project = edi.Project.load(root)
    project.fitting_mode = mode
    with contextlib.suppress(Exception):  # two points cannot settle the parameters
        project.fit_sequential() if mode == 'sequential' else project.fit_joint_scan()
    assert '32 lines, 2 points read' in capfd.readouterr().err
