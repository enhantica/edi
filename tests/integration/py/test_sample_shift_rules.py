# SPDX-License-Identifier: BSD-3-Clause
"""A sample displacement passes between programs only where both use one function of the angle.

EasyDiffraction: 2θ = 2θ_B + D cos 2θ_B + T sin 2θ_B. The other programs' rules:
FullProf (News, July 2011; the same in fp2k 8.50): SyCos cos 2θ for neutrons and for X-rays with
Ilo 3 or -2, SyCos cos θ for X-rays with any other Ilo; SySin sin 2θ always.
TOPAS (Technical Reference, th2_offset): a line moves by -2 Rad Specimen_Displacement cos θ / Rs.
MAUD (Theta2ThetaMeasurement, DiffrDataFile): cos θ and sin θ in Bragg-Brentano geometry.
"""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parents[3] / 'tests/fixtures/legacy_powder_projects'

# One Si atom in a primitive cubic cell of 4 Å at 1.5 Å.
PCR = """COMM one silicon atom in a cube
!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut
{job} 7 1 0 0 0 0 0 0 {ilo} 0 0 0 0 0 0 0 0 1
!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana
0 0 1 0 1 0 0 0 0 3 0 0 0 1 0 0 0
! Lambda1 Lambda2 Ratio Bkpos Wdt Cthm muR AsyLim Rpolarz 2nd-muR -> Patt# 1
1.5 1.5 0 40 30 {cthm} 0 0 0 0
!NCY Eps R_at R_an R_pr R_gl Thmin Step Thmax PSD Sent0
1 0.1 1 1 1 1 20 0.02 92 0 0
{fitted} !Number of refined parameters
! Zero Code SyCos Code SySin Code Lambda Code MORE ->Patt# 1
0 0 {cos} {code} {sin} 0 0 0 0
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
NEUTRON, XRAY = 3, 2

# (100), (220), (321): 2θ_B = 2 asin(1.5 √N / 8) with N = 1, 8, 14, and 0.5 of each function.
BRAGG = (21.6136, 64.0560, 89.1050)
COS_2THETA = (0.4648, 0.2187, 0.0078)
SIN_2THETA = (0.1842, 0.4496, 0.4999)


def _pcr(folder: Path, job: int, ilo: int = 0, **values: float) -> edi.Project:
    given = {'cos': 0, 'sin': 0, 'code': 0, 'fitted': 0, 'cthm': 0} | values
    path = folder / 'cube.pcr'
    path.write_text(
        PCR.format(job=job, ilo=ilo, atom='SI' if job == XRAY else 'Si', **given), encoding='utf-8'
    )
    return edi.Project.load(str(path))


def _shifts(project: edi.Project) -> list[float]:
    project.calculate()
    data = project.experiments[0].data
    x, y = np.asarray(data.two_theta), np.asarray(data.intensity_calc)
    centres = []
    for angle in BRAGG:
        near = np.abs(x - angle - 0.25) < 0.6
        top = x[near][np.argmax(y[near])]
        peak = np.abs(x - top) < 0.2
        centres.append(float(np.sum(x[peak] * y[peak]) / np.sum(y[peak])))
    return [centre - angle for centre, angle in zip(centres, BRAGG, strict=True)]


@pytest.mark.parametrize(('job', 'ilo'), [(NEUTRON, 0), (XRAY, 3), (XRAY, -2)])
def test_fullprof_cos_2theta_shift_moves_the_lines_as_fullprof_does(tmp_path, job, ilo) -> None:
    project = _pcr(tmp_path, job, ilo, cos=0.5)
    assert project.experiments[0].instrument.calib_sample_displacement.value == 0.5, (
        'SyCos of a cos 2θ geometry is the sample displacement'
    )
    assert _shifts(project) == pytest.approx(COS_2THETA, abs=1e-3), (
        'the lines move by SyCos cos 2θ, as in FullProf'
    )


@pytest.mark.parametrize('job', [NEUTRON, XRAY])
def test_fullprof_sin_2theta_shift_is_read_in_both_geometries(tmp_path, job) -> None:
    assert _shifts(_pcr(tmp_path, job, sin=0.5)) == pytest.approx(SIN_2THETA, abs=1e-3), (
        'the lines move by SySin sin 2θ, as in FullProf'
    )


@pytest.mark.parametrize('ilo', [0, -1, 1, 2])
def test_fullprof_cos_theta_shift_of_xrays_is_refused(tmp_path, ilo) -> None:
    with pytest.raises(edi.IoError, match=rf'SyCos .* Ilo {ilo}: .*cos θ'):
        _pcr(tmp_path, XRAY, ilo, cos=0.5)


def test_fullprof_fitted_cos_theta_shift_is_refused_from_zero(tmp_path) -> None:
    with pytest.raises(edi.IoError, match='SyCos'):
        _pcr(tmp_path, XRAY, code=11, fitted=1)


def test_fullprof_xrays_without_a_shift_still_load(tmp_path) -> None:
    project = _pcr(tmp_path, XRAY, code=11)  # a codeword, but nothing is fitted
    held = project.experiments[0].instrument.calib_sample_displacement
    assert (held.value, held.free) == (0.0, False), (
        'a codeword of a file that fits nothing leaves the displacement fixed at zero'
    )


def _exported(project: edi.Project, folder: Path) -> dict[str, float]:
    project.export('FullProf', str(folder))
    lines = (folder / 'project.pcr').read_text(encoding='utf-8').splitlines()
    row = {}
    for header in ('!Job Npr Nba', '! Lambda1', '! Zero Code SyCos'):
        at = next(i for i, line in enumerate(lines) if line.startswith(header))
        names = lines[at].lstrip('! ').split('->')[0].split()
        row |= dict(zip(names, map(float, lines[at + 1].split()), strict=False))
    return row


# With Ilo -2 fp2k polarises by 1 - K + K cos² 2θ, K = Rpolarz, and leaves Cthm out.
@pytest.mark.parametrize(('fraction', 'rpolarz'), [(0.0, 0.0), (0.5, 0.5)])
def test_xray_displacement_is_written_for_the_cos_2theta_geometry(
    tmp_path, fraction, rpolarz
) -> None:
    project = _pcr(tmp_path, XRAY)
    instrument = project.experiments[0].instrument
    instrument.calib_sample_displacement = 0.05
    instrument.setup_polarization_coefficient = fraction
    row = _exported(project, tmp_path / 'out')
    assert (row['Ilo'], row['SyCos'], row['Cthm'], row['Rpolarz']) == (-2, 0.05, 0, rpolarz), (
        'the file names the geometry FullProf moves by cos 2θ, with the same polarization'
    )


@pytest.mark.parametrize('fraction', [0.0, 0.5])
@pytest.mark.parametrize('mu_r', [0.0, 0.7])
def test_a_written_xray_displacement_is_read_back(tmp_path, fraction, mu_r) -> None:
    project = _pcr(tmp_path, XRAY)
    experiment = project.experiments[0]
    experiment.instrument.calib_sample_displacement = 0.5
    experiment.instrument.setup_polarization_coefficient = fraction
    if mu_r:
        experiment.absorption.type = 'cylinder-hewat'
        experiment.absorption.mu_r = mu_r
    project.export('FullProf', str(tmp_path / 'out'))
    back = edi.Project.load(str(tmp_path / 'out/project.pcr'))
    held = back.experiments[0]
    assert held.instrument.calib_sample_displacement.value == pytest.approx(0.5), (
        'the displacement survives the export'
    )
    assert held.instrument.setup_polarization_coefficient.value == fraction, (
        'the polarized fraction survives the export'
    )
    assert held.instrument.setup_monochromator_twotheta.value == 0, (
        'the export adds no monochromator'
    )
    if mu_r:
        assert held.absorption.mu_r.value == pytest.approx(mu_r), (
            'the cylinder absorption survives the export'
        )
    assert _shifts(back) == pytest.approx(COS_2THETA, abs=1e-3), (
        'the lines of the exported file move by the same displacement'
    )
    project.calculate()
    written = np.asarray(experiment.data.intensity_calc)
    read = np.asarray(held.data.intensity_calc)
    assert read == pytest.approx(written, rel=1e-6, abs=1e-6 * written.max()), (
        'the exported file gives the same calculated pattern'
    )


def test_xray_displacement_beside_a_monochromator_is_not_written(tmp_path) -> None:
    project = _pcr(tmp_path, XRAY, cthm=0.8)
    project.experiments[0].instrument.calib_sample_displacement = 0.05
    with pytest.raises(edi.IoError, match='monochromator'):
        project.export('FullProf', str(tmp_path / 'out'))


@pytest.mark.parametrize('job', [NEUTRON, XRAY])
def test_other_fullprof_files_keep_the_geometry_they_had(tmp_path, job) -> None:
    project = _pcr(tmp_path, job, cthm=0.8 if job == XRAY else 0)
    if job == NEUTRON:
        project.experiments[0].instrument.calib_sample_displacement = 0.05
    row = _exported(project, tmp_path / 'out')
    assert (row['Ilo'], row['Rpolarz']) == (0, 0), (
        'a file without an X-ray displacement keeps geometry 0'
    )


def _topas(folder: Path, line: str) -> edi.Project:
    shutil.copytree(FIXTURES / 'topas', folder / 'topas')
    job = folder / 'topas/one.inp'
    text = job.read_text(encoding='utf-8')
    job.write_text(text.replace('    bkg 12.5', f'    {line}\n    bkg 12.5', 1), encoding='utf-8')
    return edi.Project.load(str(job))


@pytest.mark.parametrize(
    'line',
    ['Specimen_Displacement(!sd, -0.0893)', 'SD(sd, 0)', 'Rs 173 Specimen_Displacement(@, 0.05)'],
)
def test_topas_displacement_is_refused(tmp_path, line) -> None:
    with pytest.raises(edi.IoError, match=r'(Specimen_Displacement|SD) is not read.*cos θ'):
        _topas(tmp_path, line)


def test_topas_displacement_fixed_at_zero_loads(tmp_path) -> None:
    instrument = _topas(tmp_path, 'Rs 173 Specimen_Displacement(!sd, 0)').experiments[0].instrument
    held = instrument.calib_sample_displacement
    assert (held.value, held.free) == (0.0, False), (
        'a displacement fixed at zero moves nothing and stays fixed'
    )
    assert instrument.calib_twotheta_offset.value == -0.035, (
        'the zero shift of the file is read beside it'
    )


@pytest.mark.parametrize('change', [('value', 0.05), ('free', True)])
def test_displacement_is_not_written_to_topas(tmp_path, change) -> None:
    project = _topas(tmp_path, '')
    setattr(project.experiments[0].instrument.calib_sample_displacement, *change)
    with pytest.raises(edi.IoError, match='sample displacement is not written to TOPAS'):
        project.export('TOPAS', str(tmp_path / 'out'))


SAMPLE = "data_sample\n_pd_spec_description 'Two line powder'\n"
DATA_SET = "_pd_meas_dataset_id 'lab'\n"
DATA_FILE = "_riet_meas_datafile_name 'observed.xye'\n"


def _maud(folder: Path, after: str, line: str) -> edi.Project:
    text = (FIXTURES / 'maud/one.par').read_text(encoding='utf-8')
    assert text.count(after) == 1, 'the fixture holds the item the line goes after'
    path = folder / 'one.par'
    path.write_text(text.replace(after, after + line + '\n'), encoding='utf-8')
    return edi.Project.load(str(path))


@pytest.mark.parametrize(
    ('after', 'line'),
    [
        (SAMPLE, '_riet_par_spec_displac_z 0.1'),
        (SAMPLE, '_riet_par_spec_displac_x 0(0.01)'),
        (DATA_SET, '_riet_par_spec_displac_y -0.05 #min -10.0 #max 10.0'),
        (DATA_FILE, '_riet_par_spec_displac_z_2R 1.0E-4'),
        (DATA_FILE, '_riet_par_spec_displac_x_2R 0 #equalTo 0 + 1 * #ref3'),
    ],
)
def test_maud_displacement_is_refused(tmp_path, after, line) -> None:
    with pytest.raises(edi.IoError, match=r'a sample displacement is not read.*cos θ'):
        _maud(tmp_path, after, line)


@pytest.mark.parametrize('after', [SAMPLE, DATA_SET, DATA_FILE])
def test_maud_displacement_fixed_at_zero_loads(tmp_path, after) -> None:
    project = _maud(tmp_path, after, '_riet_par_spec_displac_z 0 #min -10.0 #max 10.0')
    assert project.experiments[0].instrument.calib_sample_displacement.value == 0.0, (
        'a displacement fixed at zero moves nothing'
    )
