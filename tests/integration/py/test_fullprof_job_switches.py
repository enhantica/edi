# SPDX-License-Identifier: BSD-3-Clause
"""FullProf's job switches either keep their meaning in EasyDiffraction or stop the import.

Expected values are typed from FullProf's laws, each confirmed with fp2k 8.50 (Jun2026):
Ilo 0, 3 and -2 share the Lorentz factor 1/(2 sin²θ cos θ) and the cylinder absorption; 3 and -2
polarize X-rays by 1 - K + K cos² 2θ with K = Rpolarz and leave Cthm out. Ilo 1 (flat detector)
is the same as 0 without a PSD angle and muR, 2 (transmission) without muR and an X-ray Cthm.
Ilo -1 has no Lorentz-polarization factor. Time of flight and integrated intensities have no Ilo.
Ste keeps the points 1, 1 + Ste, 1 + 2 Ste ... of the data file, whole steps only.
Cor multiplies the intensities by a table, Sent0 weakens the low-angle lines of X-rays with Ilo 0,
Nor 2 and 3 read several texture axes from lines of their own.
"""

from __future__ import annotations

import re
from pathlib import Path

import edi
import numpy as np
import pytest
from edi.verification import restrict_to_included

ROOT = Path(__file__).resolve().parents[3]

# One Si atom in a primitive cubic cell of 4 Å at 1.5 Å.
PCR = """COMM one silicon atom in a cube
!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut
{job} 7 1 0 {nex} 0 {nor} 0 0 {ilo} 0 0 {ste} 0 0 0 {cor} 0 1
!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana
0 0 1 0 1 0 0 0 0 3 10 0 0 1 0 0 0
! Lambda1 Lambda2 Ratio Bkpos Wdt Cthm muR AsyLim Rpolarz 2nd-muR -> Patt# 1
1.5 1.5 0 40 30 {cthm} {mur} 0 {rpolarz} 0
!NCY Eps R_at R_an R_pr R_gl Thmin Step Thmax PSD Sent0
1 0.1 1 1 1 1 {range} {psd} {sent0}
{regions}0 !Number of refined parameters
! Zero Code SyCos Code SySin Code Lambda Code MORE ->Patt# 1
0 0 0 0 0 0 0 0 0
! Background coefficients/codes for Pattern# 1
0 0 0 0 0 0
0 0 0 0 0 0
! Data for PHASE number: 1
Silicon
!Nat Dis Ang Pr1 Pr2 Pr3 Jbt Irf Isy Str Furth ATZ Nvk Npr More
1 0 0 0 0 1 0 0 0 0 0 28 0 7 0
P m -3 m <--Space group symbol
!Atom Typ X Y Z Biso Occ In Fin N_t Spc /Codes
Si {atom} 0 0 0 0.5 0.0208333 0 0 0 0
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
NEUTRON, XRAY = 1, 0  # measured; + 2 calculated

# (100), (220), (321): 2θ_B = 2 asin(1.5 √N / 8) with N = 1, 8, 14.
BRAGG = (21.6136, 64.0560, 89.1050)

AXES = """! March-Dollase multi-axial model for preferred orientation (naxes)
2
! Pref-hkl MD-r Code(MD-r) Fraction Code(Fract.)
1 0 0 0.7 0 0.6 0
1 1 1 0.6 0 0.4 0
"""


ROW = ('nex', 'nor', 'ilo', 'ste', 'cor', 'cthm', 'mur', 'rpolarz', 'psd', 'sent0')


def _load(folder: Path, job: int, extra: str = '', **given: object) -> edi.Project:
    row = dict.fromkeys(ROW, 0)
    row |= {'range': '20 0.02 92', 'regions': ''} | given
    path = folder / 'cube.pcr'
    atom = 'SI' if job in {XRAY, XRAY + 2} else 'Si'
    path.write_text(PCR.format(job=job, atom=atom, **row) + extra, encoding='utf-8')
    return edi.Project.load(str(path))


def _areas(project: edi.Project) -> np.ndarray:
    project.calculate()
    data = project.experiments[0].data
    x, y = np.asarray(data.two_theta), np.asarray(data.intensity_calc)
    return np.array([np.sum(y[np.abs(x - angle) < 0.5]) for angle in BRAGG])


@pytest.mark.parametrize('ilo', [3, -2])
def test_the_polarized_fraction_of_xrays_is_rpolarz(tmp_path, ilo) -> None:
    plain = _areas(_load(tmp_path, XRAY + 2))
    polarized = _areas(_load(tmp_path, XRAY + 2, ilo=ilo, rpolarz=0.3, cthm=0.8))
    # 0.7 + 0.3 cos² 2θ
    assert polarized / plain == pytest.approx([0.9593, 0.7574, 0.7001], abs=2e-4), (
        'Rpolarz is the polarized fraction of the X-rays, and Cthm counts for nothing'
    )


def test_a_monochromator_angle_of_ilo_0_stays_as_it_was(tmp_path) -> None:
    plain = _areas(_load(tmp_path, XRAY + 2))
    # 1 + 0.8 cos² 2θ
    ratio = _areas(_load(tmp_path, XRAY + 2, cthm=0.8)) / plain
    assert ratio == pytest.approx([1.6915, 1.1531, 1.0002], abs=2e-4), (
        'Cthm weighs the polarized part as it does in FullProf'
    )


@pytest.mark.parametrize('ilo', [3, -2])
def test_the_cylinder_absorption_is_read_with_ilo_3_and_minus_2(tmp_path, ilo) -> None:
    plain = _areas(_load(tmp_path, XRAY + 2))
    absorbed = _areas(_load(tmp_path, XRAY + 2, ilo=ilo, mur=0.7))
    # exp(-(1.7133 - 0.0368 s) 0.7 + (0.0927 + 0.375 s) 0.49), s = sin² θ (Hewat)
    assert absorbed / plain == pytest.approx([0.3177, 0.3346, 0.3497], abs=2e-4), (
        'muR weakens the lines by the absorption of a cylinder'
    )


@pytest.mark.parametrize(
    ('job', 'row'),
    [
        (NEUTRON, {'ilo': 3}),
        (NEUTRON, {'ilo': -2, 'cthm': 0.8}),
        (NEUTRON, {'ilo': 1}),
        (NEUTRON, {'ilo': 2, 'cthm': 0.8}),
        (XRAY, {'ilo': 1}),
        (XRAY, {'ilo': 2, 'rpolarz': 0.3}),
        (XRAY, {'ilo': 1, 'sent0': 40}),
        (NEUTRON, {'sent0': 40, 'psd': 5}),
        (XRAY, {'psd': 5}),
    ],
)
def test_a_geometry_with_the_same_intensities_loads(tmp_path, job, row) -> None:
    same = _areas(_load(tmp_path, job + 2, **row)) / _areas(_load(tmp_path, job + 2))
    assert same == pytest.approx([1, 1, 1], abs=1e-9), (
        'a geometry that changes no intensity in FullProf changes none here'
    )


@pytest.mark.parametrize('job', [NEUTRON, XRAY])
@pytest.mark.parametrize(
    'row',
    [
        {'ilo': -1},
        {'ilo': 1, 'psd': 5},
        {'ilo': 1, 'mur': 0.7},
        {'ilo': 2, 'mur': 0.7},
        {'ilo': 5},
        {'ilo': -3},
    ],
)
def test_a_geometry_with_other_intensities_is_refused(tmp_path, job, row) -> None:
    reason = rf'polarization geometry \(Ilo={row["ilo"]}\)'
    with pytest.raises(edi.IoError, match=reason):
        _load(tmp_path, job + 2, **row)


def test_a_transmission_monochromator_is_refused(tmp_path) -> None:
    with pytest.raises(edi.IoError, match=r'Ilo=2'):
        _load(tmp_path, XRAY + 2, ilo=2, cthm=0.8)


# Eleven points from 20.0 to 21.0 in steps of 0.1, the counts numbering them from 1.
DATA = '! a point\n' * 6 + ''.join(f'{20 + i / 10:.1f} {i + 1} 1\n' for i in range(11))


@pytest.mark.parametrize(
    ('ste', 'kept'),
    [
        (0, range(1, 12)),
        (1, range(1, 12)),
        (2, [1, 3, 5, 7, 9]),
        (3, [1, 4, 7]),
    ],
)
def test_the_points_ste_keeps_are_the_points_of_the_fit(tmp_path, ste, kept) -> None:
    (tmp_path / 'cube.dat').write_text(DATA, encoding='utf-8')
    project = _load(tmp_path, NEUTRON, ste=ste, range='20 0.1 21')
    assert list(project.experiments[0].data.intensity_meas) == list(kept), (
        'the pattern holds the points FullProf fits'
    )


def test_ste_counts_from_the_first_point_of_the_file(tmp_path) -> None:
    (tmp_path / 'cube.dat').write_text(DATA, encoding='utf-8')
    project = _load(tmp_path, NEUTRON, ste=3, range='20.2 0.1 21')
    assert list(project.experiments[0].data.intensity_meas) == [1, 4, 7], (
        'the steps start at the first point of the file, not of the range'
    )


# The points fp2k 8.50 leaves out of 20, 20.05, 20.1 ... 21.95. An edge of the region reaches back
# to the point before it, counted among the points Ste keeps.
LEFT_OUT = {
    (1, 21.02, 21.09): [21.0, 21.05],
    (1, 21.11, 21.14): [21.1],
    (1, 21.05, 21.3): [21.0, 21.05, 21.1, 21.15, 21.2, 21.25],
    (2, 21.02, 21.09): [21.0],
    (2, 21.11, 21.14): [21.1],
    (2, 21.01, 21.34): [21.0, 21.1, 21.2, 21.3],
    (3, 21.02, 21.09): [20.9, 21.05],
    (3, 21.11, 21.14): [21.05],
    (3, 21.01, 21.34): [20.9, 21.05, 21.2],
}


@pytest.mark.parametrize(('ste', 'low', 'high'), LEFT_OUT)
def test_an_excluded_region_leaves_out_the_points_ste_keeps(tmp_path, ste, low, high) -> None:
    rows = ''.join(f'{20 + 0.05 * i:.3f} 100 10\n' for i in range(40))
    (tmp_path / 'cube.dat').write_text('! a point\n' * 6 + rows, encoding='utf-8')
    regions = f'! Excluded regions (LowT HighT) for Pattern# 1\n{low} {high}\n'
    project = _load(tmp_path, NEUTRON, ste=ste, nex=1, regions=regions, range='20 0.05 21.95')
    experiment = project.experiments[0]
    points = np.asarray(experiment.data.axis())
    kept = restrict_to_included(experiment, points)
    left_out = [x for x in points if x not in kept]
    assert left_out == pytest.approx(LEFT_OUT[ste, low, high]), (
        'the fit leaves out the points FullProf leaves out'
    )


def test_a_calculated_pattern_has_no_ste(tmp_path) -> None:
    project = _load(tmp_path, NEUTRON + 2, ste=2, range='20 0.1 21')
    project.calculate()
    assert len(project.experiments[0].data.two_theta) == 11, 'Ste thins measured points only'


@pytest.mark.parametrize('cor', [1, 2])
def test_an_intensity_correction_file_is_refused(tmp_path, cor) -> None:
    with pytest.raises(edi.IoError, match=r'intensity correction file \(Cor\)'):
        _load(tmp_path, NEUTRON + 2, cor=cor)


def test_the_correction_of_a_wide_beam_is_refused(tmp_path) -> None:
    with pytest.raises(edi.IoError, match='Sent0'):
        _load(tmp_path, XRAY + 2, sent0=40)


@pytest.mark.parametrize('nor', [2, 3])
def test_texture_with_several_axes_is_refused(tmp_path, nor) -> None:
    axes = AXES.replace('\n2\n', '\n2 30\n') if nor == 3 else AXES
    with pytest.raises(edi.IoError, match=f'Nor={nor}'):
        _load(tmp_path, NEUTRON + 2, axes, nor=nor)


def test_time_of_flight_has_no_ilo(tmp_path) -> None:
    source = ROOT / 'knowledge/verification/fullprof/pd-neut-tof_si_combined/si.pcr'
    text = source.read_text(encoding='utf-8')
    job = re.search(r'^!Job.*\n(.*)', text, re.MULTILINE)
    row = job[1].split()
    row[9] = '-1'  # Ilo
    path = tmp_path / 'si.pcr'
    path.write_text(text[: job.start(1)] + ' '.join(row) + text[job.end(1) :], encoding='utf-8')
    assert len(edi.Project.load(str(path)).experiments) == 1, (
        'a time of flight pattern loads whatever Ilo says'
    )
