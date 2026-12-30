# SPDX-License-Identifier: BSD-3-Clause
"""A file of a start, step and end followed by its intensities, FullProf's Ins=0 (ADR-0141).

Every x is worked out by hand from the first line, and every uncertainty is the square root of the
counts.
"""

from __future__ import annotations

from pathlib import Path

import edi
import pytest

COUNTS = [81.0, 100.0, 121.0, 144.0, 169.0, 196.0, 225.0, 256.0, 289.0, 324.0, 361.0]
ROOTS = [9.0, 10.0, 11.0, 12.0, 13.0, 14.0, 15.0, 16.0, 17.0, 18.0, 19.0]
X = [20.0, 20.5, 21.0, 21.5, 22.0, 22.5, 23.0, 23.5, 24.0, 24.5, 25.0]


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
    data = _load(_file(tmp_path, '# counts\n20.00 0.500  25.00\n' + _rows(COUNTS, each, end))).data
    assert list(data.two_theta) == X
    assert list(data.intensity_meas) == COUNTS
    assert list(data.intensity_meas_su) == ROOTS


def test_a_time_of_flight_pattern_is_read_too(tmp_path: Path) -> None:
    data = _load(_file(tmp_path, '20.0 0.5 25.0\n' + _rows(COUNTS, 1)), 'time-of-flight').data
    assert list(data.time_of_flight) == X


def test_fewer_intensities_than_the_first_line_gives_are_refused(tmp_path: Path) -> None:
    path = _file(tmp_path, '20.00 0.500 25.00\n' + _rows(COUNTS[:-2], 1))
    with pytest.raises(Exception, match=r"'20\.00 0\.500 25\.00'.*11 points.*9 intensities"):
        _load(path)


def test_more_intensities_than_the_first_line_gives_are_said(tmp_path: Path) -> None:
    path = _file(tmp_path, '20.00 0.500 25.00\n' + _rows([*COUNTS, 5.0, 6.0], 1))
    with pytest.warns(match='gives 11 points.*last 2 values'):
        data = _load(path).data
    assert list(data.intensity_meas) == COUNTS


def test_columns_whose_first_row_looks_like_a_start_and_step_stay_columns(tmp_path: Path) -> None:
    # Its first row could be a start of 0.5, a step of 0.01 and an end of 0.9.
    data = _load(_file(tmp_path, '0.5 0.01 0.9\n0.6 0.02 0.8\n0.7 0.03 0.7\n')).data
    assert list(data.two_theta) == [0.5, 0.6, 0.7]
    assert list(data.intensity_meas) == [0.01, 0.02, 0.03]
    assert list(data.intensity_meas_su) == [0.9, 0.8, 0.7]


@pytest.mark.parametrize('each', [4, 10])
def test_a_point_before_a_line_of_other_numbers_stays_a_point(tmp_path: Path, each: int) -> None:
    # 0.5 to 0.9 in steps of 0.01 would be 41 points.
    footer = ' '.join(['7'] * each) + '\n'
    data = _load(
        _file(tmp_path, '0.5 0.01 0.9\n' + footer * 11 + '0.6 0.02 0.8\n0.7 0.03 0.7\n')
    ).data
    assert list(data.two_theta) == [0.5, 0.6, 0.7]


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
        '20.0 0.5 25.0\n' + _rows(COUNTS[:5], 5) + '! half way\n' + _rows(COUNTS[5:], 6),
        'title of the run\n20.0 0.5 25.0\n' + _rows(COUNTS, 10),
        '\n' * 9 + '20.0 0.5 25.0\n' + _rows(COUNTS, 10),
    ],
    ids=['comment among the intensities', 'title', 'blank lines'],
)
def test_comments_and_a_title_do_not_hide_the_pattern(tmp_path: Path, text: str) -> None:
    data = _load(_file(tmp_path, text)).data
    assert list(data.two_theta) == X
    assert list(data.intensity_meas) == COUNTS


def test_a_short_grid_is_read(tmp_path: Path) -> None:
    data = _load(_file(tmp_path, '20.0 0.5 21.5\n81 100 121 144\n')).data
    assert list(data.two_theta) == [20.0, 20.5, 21.0, 21.5]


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
