# SPDX-License-Identifier: BSD-3-Clause
"""FullProf's f' and f'' of X-rays against EasyDiffraction's.

FullProf keeps f' and f'' at five tube lines and takes one of them for every wavelength (values
and limits as fp2k 8.50 prints and applies them). EasyDiffraction takes them at the wavelength.
EasyDiffraction's are from Sasaki (KEK Report 88-14, 1989). The PCR can give its own values (Nsc,
ITY=2).
"""

from __future__ import annotations

import re
from pathlib import Path

import edi
import numpy as np
import pytest

# One atom in a primitive cubic cell of 4 Å.
PCR = """COMM one atom in a cube
!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut
2 7 1 0 0 {nsc} 0 0 0 0 0 0 0 0 0 0 0 0 1
!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana
0 0 1 0 1 0 0 0 0 3 0 0 0 1 0 0 0
! Lambda1 Lambda2 Ratio Bkpos Wdt Cthm muR AsyLim Rpolarz 2nd-muR -> Patt# 1
{wavelength} {wavelength} 0 40 30 0 0 0 0 0
!NCY Eps R_at R_an R_pr R_gl Thmin Step Thmax PSD Sent0
1 0.1 1 1 1 1 5 0.02 {end} 0 0
{given}0 !Number of refined parameters
! Zero Code SyCos Code SySin Code Lambda Code MORE ->Patt# 1
0 0 0 0 0 0 0 0 0
! Background coefficients/codes for Pattern# 1
0 0 0 0 0 0
0 0 0 0 0 0
! Data for PHASE number: 1
Metal
!Nat Dis Ang Pr1 Pr2 Pr3 Jbt Irf Isy Str Furth ATZ Nvk Npr More
1 0 0 0 0 1 0 0 0 0 0 0 0 7 0
P m -3 m <--Space group symbol
!Atom Typ X Y Z Biso Occ In Fin N_t Spc /Codes
A1 {atom} 0 0 0 0.5 0.0208333 0 0 0 0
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


def _load(folder: Path, atom: str, wavelength: float, *given: str, end: float = 60) -> edi.Project:
    lines = ''.join(f'{line}\n' for line in given)
    header = '! Additional scattering factors for Pattern# 1\n' if given else ''
    path = folder / 'cube.pcr'
    path.write_text(
        PCR.format(
            atom=atom, wavelength=wavelength, nsc=len(given), given=header + lines, end=end
        ),
        encoding='utf-8',
    )
    return edi.Project.load(str(path))


@pytest.mark.parametrize(
    ('atom', 'wavelength', 'line', 'fullprof'),
    [
        ('FE', 1.789, 'Cu', (-1.18, 3.20)),  # cobalt tube: FullProf has no Co line
        ('CO+2', 1.6, 'Cu', (-2.46, 3.61)),
        ('PR', 0.4417, 'Ag', (-0.86, 1.87)),
        ('AU', 1.0, 'Mo', (-2.69, 8.80)),
        ('MN', 1.9, 'Fe', (-3.37, 0.48)),
        ('HO', 1.5406, 'Cu', (-12.26, 3.70)),  # beside its absorption edge
    ],
)
def test_other_values_than_fullprof_are_named(
    tmp_path, capfd, atom, wavelength, line, fullprof
) -> None:
    _load(tmp_path, atom, wavelength)
    said = capfd.readouterr().err
    assert said.count('Warning:') == 1, 'one difference is told in one warning'
    assert f'{line} K\N{GREEK SMALL LETTER ALPHA}' in said, (
        'the warning names the tube line FullProf took'
    )
    values = re.search(r"f' = (\S+) and f'' = (\S+) in FullProf", said)
    assert [float(v) for v in values.groups()] == pytest.approx(fullprof, abs=0.05), (
        "the warning gives the f' and f'' that FullProf uses"
    )


def test_the_warning_names_both_values_and_their_effect(tmp_path, capfd) -> None:
    _load(tmp_path, 'FE', 1.789)
    # Fe at Co K-alpha (International Tables C, table 4.2.6.8): f' = -3.33, f'' = 0.49
    said = capfd.readouterr().err
    found = re.search(
        r'FullProf, (\S+) and (\S+) in EasyDiffraction, (\d+) % .* 2θ = 60\.000°', said
    )
    real, imaginary, share = map(float, found.groups())
    assert (real, imaginary) == pytest.approx((-3.33, 0.49), abs=0.06), (
        "the warning gives the f' and f'' at the wavelength of the file"
    )
    # f0 = 17.4 at 60 degrees (the same volume, table 6.1.1.4; 26 at 0): edi's f' is -3.38 in full
    assert share == pytest.approx(
        100 * ((16.22**2 + 3.20**2) / (14.02**2 + 0.49**2) - 1), abs=1
    ), 'the warning says how much the scattered intensity changes'


@pytest.mark.parametrize(
    ('atom', 'wavelength'),
    [('SI', 1.5406), ('FE', 1.5406), ('PB', 0.7093), ('FE', 0.5594)],
)
def test_the_same_intensity_needs_no_word(tmp_path, capfd, atom, wavelength) -> None:
    _load(tmp_path, atom, wavelength)
    assert 'Warning' not in capfd.readouterr().err, (
        'values that give the same intensity need no warning'
    )


def test_the_difference_counts_where_the_pattern_ends(tmp_path, capfd) -> None:
    # Ni at Cu K-alpha: -2.96 in fp2k, -3.06 in Sasaki's table. That is 0.8 % of the intensity at
    # low angle, where f0 is 27.5, and 1.4 % at 60 degrees, where it is 17.9.
    _load(tmp_path, 'NI', 1.5406, end=8)
    assert 'Warning' not in capfd.readouterr().err, (
        'the difference is too small at the angles of a short pattern'
    )
    _load(tmp_path, 'NI', 1.5406)
    assert 'for Ni' in (said := capfd.readouterr().err), (
        'the same difference counts in a pattern to 60 degrees'
    )
    assert '1 % of its scattered intensity at 2θ = 60.000°' in said, (
        'the warning says how much and at which angle'
    )


def test_given_values_that_are_replaced_are_named_once(tmp_path, capfd) -> None:
    # Two types within 1 % at zero angle: Fe by 1.1 % at 60 degrees, Si by less.
    path = tmp_path / 'cube.pcr'
    given = '! Additional scattering factors for Pattern# 1\nfe -3.30 0.49 2\nsi 0.29 0.44 2\n'
    text = PCR.format(atom='FE', wavelength=1.789, nsc=2, given=given, end=60)
    text = text.replace('\n1 0 0 0 0 1 0', '\n2 0 0 0 0 1 0')
    second = 'B1 SI 0.5 0.5 0.5 0.5 0.0208333 0 0 0 0\n0 0 0 0 0\n'
    path.write_text(
        text.replace('! Profile Parameters', second + '! Profile Parameters'), encoding='utf-8'
    )
    edi.Project.load(str(path))
    said = capfd.readouterr().err
    assert said.count('Warning:') == 1, 'the values a file gives are named in one warning'
    assert re.search(
        r"Nsc.*for Fe f' = -3\.30 .* in FullProf, -3\.38 .* 1 % .* 2θ = 60\.000°", said
    ), 'the warning names the element whose intensity changes most'


@pytest.mark.parametrize('name', ['hg', 'HG'])
def test_given_values_equal_to_the_table_are_read(tmp_path, capfd, name) -> None:
    # as in FullProf's example highpress.pcr
    project = _load(tmp_path, 'HG', 0.3774, f'{name} -1.35700 3.27900 2')
    assert 'Warning' not in capfd.readouterr().err, (
        'given values equal to the table need no warning'
    )
    assert len(project.experiments) == 1, 'the file loads with its one pattern'


def test_given_values_other_than_the_table_are_refused(tmp_path) -> None:
    # as in FullProf's example prbaco.pcr; Sasaki's f' is -1.28
    with pytest.raises(edi.IoError, match=r"Nsc.*Pr f' = -3.11 and f'' = 1.23 in FullProf, -1.28"):
        _load(tmp_path, 'PR', 0.442377, 'pr -3.11100 1.22700 2')


def test_a_given_value_is_checked_beside_a_larger_difference(tmp_path) -> None:
    # Au, not given, is off by more than the 5 % of Pr, which is given
    path = tmp_path / 'cube.pcr'
    given = '! Additional scattering factors for Pattern# 1\npr -3.11100 1.22700 2\n'
    text = PCR.format(atom='AU', wavelength=1.0, nsc=1, given=given, end=60)
    text = text.replace('\n1 0 0 0 0 1 0', '\n2 0 0 0 0 1 0')
    second = 'B1 PR 0.5 0.5 0.5 0.5 0.0208333 0 0 0 0\n0 0 0 0 0\n'
    path.write_text(
        text.replace('! Profile Parameters', second + '! Profile Parameters'), encoding='utf-8'
    )
    with pytest.raises(edi.IoError, match=r'Nsc.*for Pr'):
        edi.Project.load(str(path))


@pytest.mark.parametrize(
    'kind', ['0\n20.6809 0.545 19.0417 8.4484 21.6575 1.5729 5.9676 38.3 12.6', '1']
)
def test_a_given_form_factor_is_refused(tmp_path, kind) -> None:
    with pytest.raises(edi.IoError, match='X-ray form factor'):
        _load(tmp_path, 'HG', 0.3774, f'hg -1.35700 3.27900 {kind}')


@pytest.mark.parametrize(
    ('atom', 'wavelength', 'name', 'values'),
    [
        ('FE', 1.789, 'Fe', (-3.33, 0.49)),
        ('PR', 0.442377, 'Pr', (-1.28, 1.227)),
        ('HG', 0.3774, 'Hg', (-1.357, 3.279)),
        ('SI', 1.5406, 'Si', (0.244, 0.330)),
        ('FE+3', 0.5594, 'Fe+3', (0.244, 0.545)),
    ],
)
@pytest.mark.parametrize('displacement', [0.0, 0.05])
def test_the_export_gives_the_values_edi_uses(
    tmp_path, capfd, atom, wavelength, name, values, displacement
) -> None:
    project = _load(tmp_path, atom, wavelength)
    project.experiments[0].instrument.calib_sample_displacement = displacement
    project.export('FullProf', str(tmp_path / 'out'))
    path = tmp_path / 'out/project.pcr'
    text = path.read_text(encoding='utf-8')
    row = re.search(r'^! Additional scattering.*\n(\S+) (\S+) (\S+) 2$', text, re.MULTILINE)
    assert row[1] == name.lower(), 'the exported file gives the values of the element'
    assert (float(row[2]), float(row[3])) == pytest.approx(values, abs=0.06), (
        "the exported f' and f'' are those at the wavelength of the pattern"
    )
    job = re.search(r'^!(Job .*)\n(.*)$', text, re.MULTILINE)
    assert dict(zip(job[1].split(), job[2].split(), strict=True))['Nsc'] == '1', (
        'the pattern line counts the element whose values follow'
    )
    assert f'\nA1 {name} ' in text, 'the atom keeps its scattering type'

    capfd.readouterr()
    back = edi.Project.load(str(path))
    assert 'Warning' not in capfd.readouterr().err, (
        'the exported file reads back without a warning'
    )
    project.calculate()
    back.calculate()
    written = np.asarray(project.experiments[0].data.intensity_calc)
    read = np.asarray(back.experiments[0].data.intensity_calc)
    assert read == pytest.approx(written, rel=1e-6, abs=1e-6 * written.max()), (
        'the exported file gives the same calculated pattern'
    )


def test_a_neutron_pattern_has_none(tmp_path, capfd) -> None:
    path = tmp_path / 'cube.pcr'
    text = PCR.format(atom='FE', wavelength=1.789, nsc=0, given='', end=60)
    path.write_text(text.replace('\n2 7 1 ', '\n3 7 1 '), encoding='utf-8')
    edi.Project.load(str(path)).export('FullProf', str(tmp_path / 'out'))
    assert 'Warning' not in capfd.readouterr().err, 'neutrons have no f prime, so nothing is said'
    assert 'Additional scattering' not in (tmp_path / 'out/project.pcr').read_text(
        encoding='utf-8'
    ), "a neutron file gives no f' and f''"
