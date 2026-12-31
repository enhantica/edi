# SPDX-License-Identifier: BSD-3-Clause
"""A powder point with an intensity of zero or below stays when the file gives its uncertainty.

Leaving such points out keeps only the high half of the noise where the pattern is weak. A point
whose uncertainty would come from its own counts is still left out. The expected rows are those
written below.
"""

import csv
import math
import shutil
from pathlib import Path
from statistics import NormalDist

import edi
import pytest

SCAN = Path(__file__).resolve().parent / 'fixtures/scan_template/project'
CW, TOF = 'constant wavelength', 'time-of-flight'
ROWS = [(10, 40, 7), (11, 0, 2), (12, -3, 2.5), (13, 90, 9), (14, 0.5, 2), (15, 25, 5)]


def loaded(path, beam_mode=CW):
    """The points an experiment gets from the file."""
    experiment = edi.ExperimentFactory.from_data_path(
        name='x', data_path=str(path), beam_mode=beam_mode
    )
    data = experiment.data
    x = data.two_theta if beam_mode == CW else data.time_of_flight
    return [
        tuple(round(value, 6) for value in row)
        for row in zip(x, data.intensity_meas, data.intensity_meas_su, strict=True)
    ]


def written(folder, rows, name='a.xye'):
    path = folder / name
    path.write_text('\n'.join(' '.join(f'{v:g}' for v in row) for row in rows) + '\n')
    return path


@pytest.mark.parametrize('beam_mode', [CW, TOF])
def test_columns_keep_them(tmp_path, beam_mode):
    assert loaded(written(tmp_path, ROWS), beam_mode) == ROWS


def test_without_a_valid_uncertainty_they_are_left_out(tmp_path):
    two_columns = [row[:2] for row in ROWS]
    assert [row[0] for row in loaded(written(tmp_path, two_columns))] == [10, 13, 14, 15]
    negative = [(x, y, -1 if y <= 0 else s) for x, y, s in ROWS]
    assert [row[0] for row in loaded(written(tmp_path, negative))] == [10, 13, 14, 15]
    # One value in every row was not measured, so it is nobody's uncertainty.
    alike = [(10 + i, y, 1) for i, y in enumerate([40, 0, -3, 90, 5, 25, 60, 70, 80, 30, 20, 50])]
    kept = loaded(written(tmp_path, alike))
    assert [row[0] for row in kept] == [10, *range(13, 22)]


def test_a_zero_uncertainty_beside_others_still_means_not_measured(tmp_path):
    rows = [*ROWS, (16, 0, 0), (17, -2, 0)]
    assert loaded(written(tmp_path, rows)) == rows


def gsas(folder, kind, rows):
    records = ''.join(
        f'{x:15.4f}{y:15.4f}' + (f'{s:15.4f}' if kind == 'FXYE' else '') + '\n' for x, y, s in rows
    )
    path = folder / 'a.gsas'
    text = f'{"title":<80}\nBANK 1 {len(rows)} {len(rows)} CONST 1000 100 0 0 {kind}\n'
    path.write_text(text + records)
    return path


def test_a_gsas_file_keeps_them_with_its_own_uncertainties(tmp_path):
    rows = [(100 * x, y, s) for x, y, s in ROWS]
    assert [row[1] for row in loaded(gsas(tmp_path, 'FXYE', rows))] == [40, 0, -3, 90, 0.5, 25]
    assert [row[1] for row in loaded(gsas(tmp_path, 'FXY', rows))] == [40, 90, 0.5, 25]
    alike = [
        (1000 + 100 * i, y, 1) for i, y in enumerate([40, 0, 3, 90, 5, 25, 60, 70, 80, 30, 20])
    ]
    kept = loaded(gsas(tmp_path, 'FXYE', alike))
    assert [row[1] for row in kept] == [40, 3, 90, 5, 25, 60, 70, 80, 30, 20]


def test_a_gsas_bin_left_out_of_an_unmeasured_column_stays_out(tmp_path):
    # One value for all bins but the third is no measurement, so their counts give the
    # uncertainties; that of the third is zero, which leaves it out.
    counts = [40, 90, 50, 25, 60, 70, 80, 30, 20, 45, 55, 65]
    want = [(1000 + 100 * i, y, 0 if i == 2 else 3) for i, y in enumerate(counts)]
    path = gsas(tmp_path, 'FXYE', want)
    expected = [
        (y, pytest.approx(0 if i == 2 else math.sqrt(y))) for i, (_, y, _) in enumerate(want)
    ]
    # Time of flight: per microsecond, with bins of 100.
    per_us = [(y / 100, pytest.approx(s.expected / 100, abs=1e-6)) for y, s in expected]
    assert [row[1:] for row in loaded(path, TOF)] == per_us
    assert [row[1:] for row in loaded(path)] == expected
    (tmp_path / 'copy').mkdir()
    copy = edi._edi._copy_scan_file(str(path), str(tmp_path / 'copy'))
    assert [row[1:] for row in loaded(tmp_path / 'copy' / copy)] == expected


def test_an_ill_file_keeps_them_with_its_own_uncertainties(tmp_path):
    y = [40, 0, -3, 90, 0.5, 25]
    s = [7, 2, 2.5, 9, 2, 5]
    path = tmp_path / 'a.dat'
    path.write_text(
        'one\ntwo\nthree\n'
        f'{6:6d}{300:10.3f}{0:10.3f}{1:6d}{1000:10.1f}{1000:10.1f}\n'
        f'{10:9.3f}{1:9.3f}{15:9.3f}\n'
        + ''.join(f'{v:8.1f}' for v in y)
        + '\n'
        + ''.join(f'{v:8.1f}' for v in s)
        + '\n'
    )
    assert loaded(path) == ROWS


@pytest.mark.parametrize(('uncertainty', 'skipped'), [('50', 0), ('-1', 5)])
def test_a_scan_skips_only_those_without_an_uncertainty(tmp_path, uncertainty, skipped):
    folder = tmp_path / 'project'
    shutil.copytree(SCAN, folder)
    path = folder / 'experiments/d20_scan/all594687.dat'
    lines = path.read_text(encoding='utf-8').splitlines()
    for i in range(len(lines) - 5, len(lines)):
        lines[i] = f'{lines[i].split()[0]} -1.5 {uncertainty}'
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    project = edi.Project.load(folder)
    project.analysis.fit()
    assert project._scan_notes()['negative_points'] == skipped


def test_the_points_of_a_weak_pattern_give_its_true_level(tmp_path):
    """A constant level of 0.5 under noise of 2 comes back, not the mean of the points above 0."""
    # The normal distribution at even steps of its integral, so its mean is 0 exactly.
    noise = [NormalDist(0, 2).inv_cdf((i + 0.5) / 2000) for i in range(2000)]
    rows = [(10 + 0.05 * i, 0.5 + noise[i], 2 + 0.2 * math.sin(i)) for i in range(2000)]
    path = tmp_path / 'weak.xye'
    path.write_text('\n'.join(f'{x:.4f} {y:.6f} {s:.6f}' for x, y, s in rows) + '\n')
    kept = loaded(path)
    weights = [1 / s**2 for _, _, s in kept]
    level = sum(w * y for w, (_, y, _) in zip(weights, kept, strict=True)) / sum(weights)
    assert len(kept) == 2000
    assert level == pytest.approx(0.5, abs=0.02)


def _changed(rows, kind):
    """The rows of a scan file with a stretch as `kind` says, and the lines before them."""
    head = []
    changed = [list(row) for row in rows]
    for i, row in enumerate(changed[:12]):
        row[1] = (0, -40, 60, -3)[i % 4]
        if kind == 'no uncertainties':
            row[1] = max(row[1], 0)
        if kind == 'a zero among them':
            row[2] = 0 if i % 3 == 0 else row[2]
    if kind == 'no uncertainties':
        changed = [row[:2] for row in changed]
    if kind == 'made from the counts':
        head = ['# uncertainties: from the counts']
    if kind == 'two rows of one x, unsorted':
        changed[3:3] = [[changed[5][0], 77, 0]]
    return head, changed


KINDS = [
    'uncertainties',
    'no uncertainties',
    'a zero among them',
    'made from the counts',
    'two rows of one x, unsorted',
]


@pytest.mark.parametrize('kind', KINDS)
def test_a_scan_holds_the_points_a_load_holds(tmp_path, kind):
    folder = tmp_path / 'project'
    shutil.copytree(SCAN, folder)
    expected = {}
    for path in sorted((folder / 'experiments/d20_scan').iterdir()):
        lines = path.read_text(encoding='utf-8').splitlines()
        rows = [r for line in lines if len(r := line.split()) == 3 and r[0][0].isdigit()]
        head, rows = _changed([[float(v) for v in row] for row in rows], kind)
        head += [line for line in lines if line.startswith('TEMP')]
        text = [' '.join(f'{v:.10g}' for v in row) for row in rows]
        path.write_text('\n'.join([*head, *text]) + '\n', encoding='utf-8')
        expected[path.stem] = loaded(path)
    project = edi.Project.load(folder)
    project._save_scan_patterns(tmp_path / 'patterns')
    for name, points in expected.items():
        with (tmp_path / 'patterns' / f'{name}.csv').open(encoding='utf-8') as table:
            columns = ('two_theta', 'intensity_meas', 'intensity_meas_su')
            scanned = [tuple(float(row[c]) for c in columns) for row in csv.DictReader(table)]
        assert scanned == [pytest.approx(point, rel=1e-6) for point in points]
        assert any(y <= 0 for _, y, _ in points) == (
            kind in {'uncertainties', 'a zero among them', 'two rows of one x, unsorted'}
        )


def test_a_point_below_zero_never_changes_the_weight_of_another(tmp_path):
    above = [(10 + i, 100 + 7 * i, 10 + 0.3 * i) for i in range(20)]
    placeholders = [(10 + i, 100 + 7 * i, 4) for i in range(20)]
    for rows in (above, placeholders):
        alone = loaded(written(tmp_path, rows))
        for below in [(5, -3, 2), (5, 0, 1e9), (5, -8, 1e-12), (5, -1, -1)]:
            both = loaded(written(tmp_path, [*rows, below]))
            assert [row for row in both if row[1] > 0] == alone


def test_a_load_says_how_many_of_them_count(tmp_path):
    with pytest.warns(match='2 of 6 points are at or below zero with an uncertainty of their own'):
        loaded(written(tmp_path, ROWS))
