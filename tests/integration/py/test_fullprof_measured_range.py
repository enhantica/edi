# SPDX-License-Identifier: BSD-3-Clause
"""The points of a measured FullProf pattern.

FullProf fits every point of the data file: "for normal refinement the triplet Thmin, Step,
Thmax is superseded by reading the provided file" (manual, line 9). fp2k 8.50 does so for every
data format, at constant wavelength and by time of flight, and takes the interval of a Chebyshev
background from the file too.
"""

from __future__ import annotations

import re
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[3]
TOF = ROOT / 'knowledge/verification/fullprof/pd-neut-tof_si-sepd'

PCR = """COMM one atom in a cube
!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut
{job} 7 1 {nba} 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1
!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana
0 0 1 0 1 0 0 0 0 3 {ins} 0 0 1 0 0 0
! Lambda1 Lambda2 Ratio Bkpos Wdt Cthm muR AsyLim Rpolarz 2nd-muR -> Patt# 1
1.5 1.5 0 40 30 0 0 0 0 0
!NCY Eps R_at R_an R_pr R_gl Thmin Step Thmax PSD Sent0
1 0.1 1 1 1 1 {low} 0.05 {high} 0 0
0 !Number of refined parameters
! Zero Code SyCos Code SySin Code Lambda Code MORE ->Patt# 1
0 0 0 0 0 0 0 0 0
! Background coefficients/codes for Pattern# 1
{background}! Data for PHASE number: 1
Metal
!Nat Dis Ang Pr1 Pr2 Pr3 Jbt Irf Isy Str Furth ATZ Nvk Npr More
1 0 0 0 0 1 0 0 0 0 0 0 0 7 0
P m -3 m <--Space group symbol
!Atom Typ X Y Z Biso Occ In Fin N_t Spc /Codes
A1 FE 0 0 0 0.5 0.0208333 0 0 0 0
0 0 0 0 0
! Profile Parameters for Pattern # 1
! Scale Shape1 Bov Str1 Str2 Str3 Strain-Model
1 0 0 0 0 0 0
0 0 0 0 0 0
! U V W X Y GauSiz LorSiz Size-Model
0 0 0.0025 0 0 0 0 0
0 0 0 0 0 0 0
! a b c alpha beta gamma
4 4 4 90 90 90
0 0 0 0 0 0
! Pref1 Pref2 Asy1 Asy2 Asy3 Asy4 S_L D_L
0 0 0 0 0 0 0 0
0 0 0 0 0 0 0 0
"""

# 40 points, 20 to 21.95 degrees in steps of 0.05, as each format writes them
COUNTS = [1000 + i for i in range(40)]
GRID = '20.000 0.050 21.950'


def _rows(text) -> str:
    return ''.join(''.join(text(y) for y in COUNTS[i : i + 10]) + '\n' for i in range(0, 40, 10))


def _xy() -> str:
    return '! x y sigma\n' * 6 + ''.join(
        f'{20 + 0.05 * i:.3f} {y} {y**0.5:.3f}\n' for i, y in enumerate(COUNTS)
    )


DETECTORS = _rows(lambda y: f' 1{y:6d}')
FILES = {
    0: f'{GRID} title\n' + _rows(lambda y: f'{y} '),
    1: f'{GRID}\n' + DETECTORS,
    5: f'a\nb\nc\n{40:6d} {10:10.3f}{10:10.3f}{1:5d}{1:10.1f}{1:10.1f}\n'
    f'{20:10.3f}{0.05:10.3f}{21.95:10.3f}\n'
    + _rows(lambda y: f'{y:8.1f}')
    + _rows(lambda y: f'{y**0.5:8.2f}'),
    6: f'title\n{"":16}{0.05:8.3f}\n{20:8.3f}\n{1000:8.0f}{1000:8.0f}\n'
    f'{DETECTORS}{" 1     1" * 10}\n   -1000\n',
    8: f'a\nb\n{GRID}\n' + _rows(lambda y: f'{y:8.0f}') + _rows(lambda y: f'{y**0.5:8.0f}'),
    10: _xy(),
}
POLYNOMIAL = '10 0 0 0 0 0\n0 0 0 0 0 0\n'
CHEBYSHEV = POLYNOMIAL + '0 0 0 0 0 0\n' * 6


def _pcr(folder: Path, low, high, ins=10, job=1, nba=0) -> Path:
    background = CHEBYSHEV if nba == -5 else POLYNOMIAL
    text = PCR.format(job=job, nba=nba, ins=ins, low=low, high=high, background=background)
    path = folder / 'cube.pcr'
    path.write_text(text, encoding='utf-8')
    if abs(job) < 2:
        path.with_suffix('.dat').write_text(FILES[ins], encoding='utf-8')
    return path


@pytest.mark.parametrize('ins', FILES)
def test_every_point_of_the_file_is_read(tmp_path, capfd, ins) -> None:
    data = edi.Project.load(str(_pcr(tmp_path, 20.3, 21.2, ins))).experiments[0].data
    assert np.asarray(data.two_theta) == pytest.approx(20 + 0.05 * np.arange(40)), (
        'every point of the file is read, whatever range the PCR names'
    )
    assert np.asarray(data.intensity_meas) == pytest.approx(COUNTS), (
        'every count of the file is read'
    )
    assert 'every point of cube.dat, 20.000 to 21.950' in capfd.readouterr().err, (
        'the import says that the range of the PCR leaves nothing out'
    )


@pytest.mark.parametrize('lines', [0, 1, 5, 6, 8])
def test_the_first_six_lines_of_an_xy_file_hold_no_point(tmp_path, lines) -> None:
    path = _pcr(tmp_path, 20, 21.95)
    rows = _xy().splitlines(keepends=True)[6:]
    path.with_suffix('.dat').write_text('! x y sigma\n' * lines + ''.join(rows), encoding='utf-8')
    data = edi.Project.load(str(path)).experiments[0].data
    assert np.asarray(data.intensity_meas) == pytest.approx(COUNTS[max(6 - lines, 0) :]), (
        'only rows after the first six lines are points, as in FullProf'
    )


@pytest.mark.parametrize('last', [1, 5, 10])
def test_the_last_line_of_a_d1a_file_holds_no_point(tmp_path, last) -> None:
    path = _pcr(tmp_path, 20, 21.95, ins=6)
    text = FILES[6].splitlines(keepends=True)
    path.with_suffix('.dat').write_text(
        ''.join([*text[:-2], ' 1     1' * last + '\n', text[-1]]), encoding='utf-8'
    )
    data = edi.Project.load(str(path)).experiments[0].data
    assert np.asarray(data.intensity_meas) == pytest.approx(COUNTS), (
        'the counts of the last line before the end mark are no points, as in FullProf'
    )


@pytest.mark.parametrize(('low', 'high'), [(20, 21.95), (10, 90)])
def test_a_range_that_cuts_nothing_needs_no_word(tmp_path, capfd, low, high) -> None:
    data = edi.Project.load(str(_pcr(tmp_path, low, high))).experiments[0].data
    assert len(data.two_theta) == 40, 'a wider range reads the same points'
    assert 'every point' not in capfd.readouterr().err, 'a range that cuts nothing needs no note'


def test_every_point_of_a_time_of_flight_file_is_read(tmp_path) -> None:
    shutil.copy(TOF / 'fixed.dat', tmp_path)
    text = (TOF / 'fixed.pcr').read_text(encoding='utf-8')
    changed = re.sub(r'2000\.0000 (\S+) 29995\.0000', r'5000 \1 20000', text)
    assert changed != text, 'the PCR of the example names the range that is changed'
    (tmp_path / 'fixed.pcr').write_text(changed, encoding='utf-8')
    data = edi.Project.load(str(tmp_path / 'fixed.pcr')).experiments[0].data
    assert len(data.time_of_flight) == 5600, (
        'every point of a time of flight file is read, whatever range the PCR names'
    )
    assert (data.time_of_flight[0], data.time_of_flight[-1]) == (2000, 29995), (
        'the first and the last point are those of the file'
    )


def test_a_calculated_pattern_has_the_range_of_the_pcr(tmp_path) -> None:
    experiment = edi.Project.load(str(_pcr(tmp_path, 20.3, 21.2, job=3))).experiments[0]
    # 0.9 / 0.05 + 1 = 19 points, the end included
    x = np.asarray(experiment.data.two_theta)
    assert x == pytest.approx(20.3 + 0.05 * np.arange(19)), (
        'a calculated pattern has the range and the step of the PCR'
    )


def test_a_chebyshev_background_spans_the_file(tmp_path) -> None:
    experiment = edi.Project.load(str(_pcr(tmp_path, 20.3, 21.2, nba=-5))).experiments[0]
    assert experiment.background_x_min == pytest.approx(20), (
        'the background starts at the first point of the file, as in FullProf'
    )
    assert experiment.background_x_max == pytest.approx(21.95), (
        'the background ends at the last point of the file, as in FullProf'
    )


def _export(project: edi.Project, folder: Path) -> list[str]:
    project.export('FullProf', str(folder))
    lines = next(folder.glob('*.dat')).read_text(encoding='utf-8').splitlines()
    return [line for line in lines[6:] if line.strip()]


def test_the_export_writes_the_measured_points_alone(tmp_path) -> None:
    project = edi.Project.load(str(_pcr(tmp_path, 20, 21.95)))
    rows = [list(map(float, row.split())) for row in _export(project, tmp_path / 'out')]
    assert [row[1] for row in rows] == pytest.approx(COUNTS), (
        'the exported file holds the measured points and no other'
    )
    back = edi.Project.load(str(tmp_path / 'out/project.pcr')).experiments[0].data
    assert np.asarray(back.intensity_meas) == pytest.approx(COUNTS), (
        'the exported file reads back as the same points'
    )


def test_the_closing_record_of_earlier_exports_is_no_point(tmp_path) -> None:
    path = _pcr(tmp_path, 20, 21.95)
    rows = _xy().splitlines()[6:]
    head = [
        'XYDATA cube',
        '! Exported by EasyDiffraction',
        '! X Y sigma',
        '! Final record is an unmeasured grid boundary outside the calculation range',
        'INTER 1 1 0 0',
        'TEMP 0',
    ]
    path.with_suffix('.dat').write_text(
        '\n'.join([*head, *rows, '22 0 1']) + '\n', encoding='utf-8'
    )
    data = edi.Project.load(str(path)).experiments[0].data
    assert np.asarray(data.intensity_meas) == pytest.approx(COUNTS), (
        'the closing record of an earlier export is no measured point'
    )


def test_a_closing_record_taken_out_by_hand_costs_no_point(tmp_path) -> None:
    path = _pcr(tmp_path, 20, 21.95)
    note = '! Final record is an unmeasured grid boundary outside the calculation range\n'
    path.with_suffix('.dat').write_text(_xy().replace('! x y sigma\n', note, 1), encoding='utf-8')
    data = edi.Project.load(str(path)).experiments[0].data
    assert np.asarray(data.intensity_meas) == pytest.approx(COUNTS), (
        'a note without its closing record costs no measured point'
    )


def _chebyshev_curve(project, x):
    """The background as numpy draws it from the terms and their interval."""
    experiment = project.experiments[0]
    low, high = experiment.background_x_min, experiment.background_x_max
    terms = {term.order: term.coef.value for term in experiment.background_terms}
    series = [terms.get(order, 0.0) for order in range(max(terms) + 1)]
    return np.polynomial.chebyshev.chebval((2 * x - low - high) / (high - low), series)


def test_a_chebyshev_interval_wider_than_the_file_keeps_its_curve(tmp_path) -> None:
    project = edi.Project.load(str(_pcr(tmp_path, 20, 21.95, nba=-5)))
    experiment = project.experiments[0]
    experiment.background_x_max = 30.0
    for term in experiment.background_terms:
        term.coef.value = {0: 50.0, 1: -20.0, 2: 7.0}.get(term.order, 0.0)
    x = np.linspace(20, 21.95, 40)
    wide = _chebyshev_curve(project, x)
    assert np.ptp(wide) > 1, 'the curve to keep is no constant'

    project.export('FullProf', str(tmp_path / 'other'))
    copy = edi.Project.load(str(next((tmp_path / 'other').glob('*.pcr'))))

    # FullProf takes the interval from the file, so the copy has the file's and other terms.
    assert copy.experiments[0].background_x_max == pytest.approx(21.95), (
        "the copy's interval ends where its file does"
    )
    assert _chebyshev_curve(copy, x) == pytest.approx(wide, rel=1e-6), (
        'the copy draws the background of the project'
    )


JOB = '1 7 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1'


def _with_ste(folder, ste):
    path = _pcr(folder, 20, 21.95)
    text = path.read_text(encoding='utf-8')
    assert text.count(JOB) == 1, 'the job line holds Ste at its thirteenth place'
    path.write_text(
        text.replace(JOB, f'1 7 1 0 0 0 0 0 0 0 0 0 {ste} 0 0 0 0 0 1'), encoding='utf-8'
    )
    return path


@pytest.mark.parametrize(('ste', 'points'), [(3, 13), (40, 1)])
def test_ste_leaves_the_points_fullprof_fits(tmp_path, ste, points) -> None:
    # fp2k 8.50 on the same files fits 13 of the 40 points with Ste 3 and one with Ste 40.
    data = edi.Project.load(str(_with_ste(tmp_path, ste))).experiments[0].data
    assert list(data.two_theta) == pytest.approx([20 + 0.05 * ste * i for i in range(points)]), (
        'the pattern holds the points FullProf fits'
    )


def test_a_pattern_without_a_point_left_is_refused(tmp_path) -> None:
    # fp2k 8.50 stops on this file: 40 points hold no whole step of 41.
    with pytest.raises(
        edi.IoError, match=r'No observations in the FullProf calculation range: cube\.dat'
    ):
        edi.Project.load(str(_with_ste(tmp_path, 41)))


@pytest.mark.parametrize(
    ('first', 'last', 'said'), [('19.99996', '21.95004', False), ('19.9999', '21.950', True)]
)
def test_the_files_range_rounded_to_four_decimals_needs_no_word(
    tmp_path, capfd, first, last, said
) -> None:
    # fp2k 8.50 saves the range of the data file with four decimals.
    path = _pcr(tmp_path, 20, 21.95)
    data = path.with_suffix('.dat')
    data.write_text(
        data
        .read_text(encoding='utf-8')
        .replace('20.000 ', first + ' ')
        .replace('21.950 ', last + ' '),
        encoding='utf-8',
    )
    assert len(edi.Project.load(str(path)).experiments[0].data.two_theta) == 40, (
        'a range that differs in the rounding leaves no point out'
    )
    assert ('every point' in capfd.readouterr().err) == said, (
        'only a range that differs by more than the rounding is told'
    )
