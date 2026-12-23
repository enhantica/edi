# SPDX-License-Identifier: BSD-3-Clause
"""A classical FullProf magnetic phase on a centred lattice.

FullProf repeats the atoms of such a phase by the lattice its symbol names, so the file lists one
atom of each centred set. A phase with 'F -1' and one atom is the same crystal as one with 'P -1'
and four, and both must give one pattern. The control files are made up. The intensities quoted
below are the calculated column (Ycal) FullProf 8.50 (fp2k) writes for these same control files.
"""

import re

import edi
import numpy as np
import pytest

# The points beside the origin of each centred cell (International Tables A, table 2.1.1.2; R on
# hexagonal axes in the obverse setting).
LATTICE = {
    'P': [],
    'I': [(1 / 2, 1 / 2, 1 / 2)],
    'F': [(0, 1 / 2, 1 / 2), (1 / 2, 0, 1 / 2), (1 / 2, 1 / 2, 0)],
    'A': [(0, 1 / 2, 1 / 2)],
    'B': [(1 / 2, 0, 1 / 2)],
    'C': [(1 / 2, 1 / 2, 0)],
    'R': [(2 / 3, 1 / 3, 1 / 3), (1 / 3, 2 / 3, 2 / 3)],
}
ORTHORHOMBIC = '4.100000 6.300000 5.200000 90.000000 90.000000 90.000000'
HEXAGONAL = '5.100000 5.100000 7.300000 90.000000 90.000000 120.000000'
IDENTITY = ['SYMM x,y,z', 'MSYM u,v,w,0.0']
# A moment along z in mmm: the twofold axis along z keeps it, the other two reverse it.
AXES = [
    *IDENTITY,
    *('SYMM -x,-y,z', 'MSYM -u,-v,w,0.0'),
    *('SYMM x,-y,-z', 'MSYM -u,v,w,0.0'),
    *('SYMM -x,y,-z', 'MSYM u,-v,w,0.0'),
]


def _nuclear_atoms(atoms):
    for label, kind, x, y, z, occupancy in atoms:
        yield f'{label} {kind} {x:.5f} {y:.5f} {z:.5f} 0.30000 {occupancy:.5f} 0 0 0 0'
        yield '0.00 0.00 0.00 0.00 0.00'


def _magnetic_atoms(symbol, operators, centre, atoms):
    yield f'{symbol}   <--Space group symbol for hkl generation'
    yield '!Nsym Cen Laue MagMat'
    yield f'{len(operators) // 2} {centre} 1 1'
    yield '!'
    yield from operators
    yield '!'
    yield '!Atom   Typ  Mag Vek    X      Y      Z       Biso    Occ      Rx      Ry      Rz'
    yield '!     Ix     Iy     Iz    beta11  beta22  beta33    MagPh'
    for label, x, y, z, occupancy, moment in atoms:
        position = f'{x:.6f} {y:.6f} {z:.6f}'
        yield f'{label} MFE3 1 0 {position} 0.30000 {occupancy:.5f} 0.000 0.000 {moment}'
        yield '0.00 0.00 0.00 0.00 0.00 0.00 0.00 0.00'
        yield '0.000 0.000 0.000 0.000 0.000 0.000 0.00000'
        yield '0.00 0.00 0.00 0.00 0.00 0.00 0.00'


def _profile(pattern, phase, cell):
    return [
        f'!-------> Profile Parameters for Pattern #   {pattern}  ----> Phase #   {phase}',
        '!  Scale        Shape1      Bov      Str1      Str2      Str3   Strain-Model',
        '1.0000 0.00000 0.00000 0.00000 0.00000 0.00000 0',
        '0.00 0.000 0.000 0.000 0.000 0.000',
        '!       U         V          W           X          Y        GauSiz   LorSiz Size-Model',
        '0.100000 -0.280000 0.320000 0.000000 0.010000 0.000000 0.000000 0',
        '0.00 0.00 0.00 0.000 0.00 0.000 0.000',
        '!     a          b         c        alpha      beta       gamma      #Cell Info',
        cell,
        '0.00 0.00 0.00 0.00000 0.00000 0.00000',
        '!  Pref1    Pref2      Asy1     Asy2     Asy3     Asy4      S_L      D_L',
        '0.00000 0.00000 0.00000 0.00000 0.00000 0.00000 0.00000 0.00000',
        '0.00 0.00 0.00 0.00 0.00 0.00 0.00 0.00',
    ]


def _title(phase, name):
    bar = '!' + 79 * '-'
    phase_line = (
        f'!  Data for PHASE number:   {phase}  ==> Current R_Bragg for Pattern#  1:   0.0000'
    )
    return [bar, phase_line, bar, name, '!']


def _zero_and_background(pattern):
    return [
        f'!  Zero    Code    SyCos    Code   SySin    Code  Lambda     Code ->Patt# {pattern}',
        '0.00000 0.00 0.00000 0.0 0.00000 0.0 0.000000 0.00 0',
        f'!   Background coefficients/codes  for Pattern#  {pattern}  (Polynomial of 6th degree)',
        '10.000 0.000 0.000 0.000 0.000 0.000',
        '0.00 0.00 0.00 0.00 0.00 0.00',
        '!',
    ]


_WAVELENGTH = '! Lambda1  Lambda2    Ratio    Bkpos    Wdt    Cthm     muR   AsyLim   Rpolarz'
_ATOMS = '!Atom   Typ       X        Y        Z     Biso       Occ     In Fin N_t Spc /Codes'


def two_patterns(nuclear_symbol, nuclear, magnetic, cell):
    """Two wavelengths, with the magnetic atoms in a phase of their own."""

    def phase(number, name, count, kind):
        lines = [
            *_title(number, name),
            '!Nat Dis Ang Jbt Isy Str Furth        ATZ     Nvk More',
            f'{count} 0 0 {kind} 0 0 1000.0000 0 0',
            '!Contributions (0/1) of this phase to the  2 patterns',
            '1 1',
        ]
        for pattern in (1, 2):
            lines += [
                f'!Irf Npr Jtyp  Nsp_Ref Ph_Shift for Pattern#  {pattern}',
                '0 7 0 0 0',
                f'! Pr1    Pr2    Pr3   Brind.   Rmua   Rmub   Rmuc     for Pattern#  {pattern}',
                '0.000 0.000 1.000 1.000 0.000 0.000 0.000',
            ]
        return [*lines, '!']

    lines = [
        *('COMM made up', 'NPATT 2 1 1', 'W_PAT 0.500 0.500', '!Nph Dum Ias Nre Cry Opt Aut'),
        '2 0 0 0 0 0 0',
        '!Job Npr Nba Nex Nsc Nor Iwg Ilo Res Ste Uni Cor Anm Int',
        '1 7 0 0 0 0 0 0 0 0 0 0 0 0  !-> Patt#: 1',
        '1 7 0 0 0 0 0 0 0 0 0 0 0 0  !-> Patt#: 2',
        *('!', '!File names of data(patterns) files', 'first.dat', 'second.dat', '!'),
        *('!Mat Pcr NLI Rpa Sym Sho', '0 2 0 0 0 0'),
        '!Ipr Ppl Ioc Ls1 Ls2 Ls3 Prf Ins Hkl Fou Ana',
        *('0 0 1 0 0 0 3 10 0 0 0  !-> Patt#: 1', '0 0 1 0 0 0 3 10 0 0 0  !-> Patt#: 2', '!'),
    ]
    for pattern, wavelength in ((1, 1.8), (2, 2.4)):
        lines += [
            f'{_WAVELENGTH}  -> Patt# {pattern}',
            f'{wavelength} {wavelength} 0.00000 79.000 30.000 0.0000 0.0000 180.00 0.0000 0.0000',
            '!',
        ]
    lines += ['!NCY  Eps  R_at  R_an  R_pr  R_gl', '0 0.05 0.50 0.50 0.50 0.50']
    for pattern in (1, 2):
        lines += [
            f'!     Thmin       Step       Thmax    PSD    Sent0  -> Patt#: {pattern}',
            '8.0000 0.100000 90.0000 0.000 0.000',
        ]
    lines += ['!', '0    !Number of refined parameters', '!']
    lines += [*_zero_and_background(1), *_zero_and_background(2)]
    lines += phase(1, 'nuclear', len(nuclear), '0 0')
    lines += [f'{nuclear_symbol}   <--Space group symbol', _ATOMS, *_nuclear_atoms(nuclear)]
    lines += [*_profile(1, 1, cell), *_profile(2, 1, cell)]
    lines += [*phase(2, 'magnetic', len(magnetic[-1]), '1 -1'), *_magnetic_atoms(*magnetic)]
    lines += [*_profile(1, 2, cell), *_profile(2, 2, cell)]
    lines += ['!  2Th1/TOF1    2Th2/TOF2  Pattern to plot', '8.000 90.000 1', '8.000 90.000 1', '']
    return '\n'.join(lines)


def one_pattern(nuclear_symbol, nuclear, magnetic, cell=ORTHORHOMBIC):
    """One wavelength, with a magnetic phase laid over the nuclear one."""

    def phase(number, name, count, kind):
        return [
            *_title(number, name),
            '!Nat Dis Ang Pr1 Pr2 Pr3 Jbt Irf Isy Str Furth       ATZ    Nvk Npr More',
            f'{count} 0 0 0.0 0.0 1.0 {kind} 0 0 1000.000 0 7 0',
            '!',
        ]

    lines = [
        *('COMM made up', '! Files => DAT-file: made_up.dat,  PCR-file: made_up'),
        '!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut',
        *('1 7 2 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0', '!'),
        '!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana',
        *('0 0 1 0 2 0 0 0 0 3 10 0 0 0 0 0 0', '!', _WAVELENGTH),
        '1.8 1.8 0.00000 79.000 30.000 0.0000 0.0000 180.00 0.0000 0.0000',
        '!',
        '!NCY  Eps  R_at  R_an  R_pr  R_gl     Thmin       Step       Thmax    PSD    Sent0',
        '0 0.05 0.50 0.50 0.50 0.50 8.0000 0.100000 90.0000 0.000 0.000',
        *('!', '0    !Number of refined parameters', '!'),
        *_zero_and_background(1),
        *phase(1, 'nuclear', len(nuclear), '0 0 0'),
        f'{nuclear_symbol}   <--Space group symbol',
        _ATOMS,
        *_nuclear_atoms(nuclear),
        *_profile(1, 1, cell),
        *phase(2, 'magnetic', len(magnetic[-1]), '1 0 -1'),
        *_magnetic_atoms(*magnetic),
        *_profile(1, 2, cell),
        *('!  2Th1/TOF1    2Th2/TOF2  Pattern to plot', '8.000 90.000 1', ''),
    ]
    return '\n'.join(lines)


def write(folder, text):
    folder.mkdir()
    data = ''.join(f'{8 + 0.1 * i:.4f} 100.0 10.0\n' for i in range(821))
    for name in ('first.dat', 'second.dat', 'made_up.dat'):
        (folder / name).write_text(data, encoding='utf-8')
    (folder / 'made_up.pcr').write_text(text, encoding='utf-8')
    return folder / 'made_up.pcr'


# Two atoms at general positions, so every lattice, and each setting of R, gives its own pattern.
ATOMS = [('Fe1', 0.10, 0.20, 0.30, 1.0, '3.000'), ('Fe2', 0.35, 0.05, 0.42, 1.0, '-2.000')]


def separate_phase(letter, *, written_out):
    atoms = list(ATOMS)
    if written_out:
        atoms += [
            (f'{label}{n}', (x + u) % 1, (y + v) % 1, (z + w) % 1, occupancy, moment)
            for n, (u, v, w) in enumerate(LATTICE[letter], 1)
            for label, x, y, z, occupancy, moment in ATOMS
        ]
    symbol = 'P -1' if written_out else f'{letter} -1'
    cell = HEXAGONAL if letter == 'R' else ORTHORHOMBIC
    return two_patterns('P 1', [('O1', 'O', 0, 0, 0, 1.0)], (symbol, IDENTITY, 1, atoms), cell)


def calculated(control):
    project = edi.Project.load(control)
    project.analysis.calculate()
    return [
        (np.asarray(experiment.data.two_theta), np.asarray(experiment.data.intensity_calc))
        for experiment in project.experiments
    ]


def assert_one_pattern(actual, expected):
    assert len(actual) == len(expected), 'both files hold the same patterns'
    for (_, first), (_, second) in zip(actual, expected, strict=True):
        np.testing.assert_allclose(first, second, rtol=0, atol=1e-4 * np.nanmax(second))


def at(pattern, angle):
    two_theta, intensity = pattern
    return intensity[np.argmin(np.abs(two_theta - angle))]


# FullProf 8.50, for each lattice and wavelength: its strongest point, and a point where a lattice
# taken as primitive gives too much. The written-out files give FullProf the same values.
FULLPROF = {
    'I': [{30.4: 172.757, 16.4: 38.671}, {40.9: 109.143, 49.5: 26.544}],
    'F': [{36.6: 543.933, 30.4: 28.292}, {49.5: 341.692, 40.9: 21.123}],
    'A': [{36.6: 163.456, 30.4: 28.255}, {49.5: 105.328, 40.9: 21.111}],
    'B': [{16.4: 171.113, 30.4: 28.268}, {49.5: 105.329, 40.9: 21.115}],
    'C': [{30.4: 172.737, 16.4: 38.670}, {40.9: 109.137, 22.0: 26.472}],
    'R': [{27.6: 659.325, 23.5: 54.010}, {37.0: 402.783, 31.5: 35.797}],
}


@pytest.mark.parametrize('letter', list(FULLPROF))
def test_a_centred_magnetic_phase_is_the_crystal_written_out(tmp_path, letter):
    centred = calculated(write(tmp_path / 'centred', separate_phase(letter, written_out=False)))
    written = calculated(write(tmp_path / 'written', separate_phase(letter, written_out=True)))
    assert_one_pattern(centred, written)
    for pattern, points in zip(centred, FULLPROF[letter], strict=True):
        for angle, intensity in points.items():
            assert at(pattern, angle) == pytest.approx(intensity, rel=1e-2), (letter, angle)


# FullProf 8.50 gives the two spellings of each pair the same pattern. Group 2 is P -1.
@pytest.mark.parametrize(('letter', 'spelling'), [('F', 'f -1'), ('P', '2')])
def test_a_symbol_in_another_spelling_names_the_same_lattice(tmp_path, letter, spelling):
    text = separate_phase(letter, written_out=False)
    usual = calculated(write(tmp_path / 'usual', text))
    other = text.replace(f'{letter} -1 ', f'{spelling} ')
    assert other != text
    assert_one_pattern(calculated(write(tmp_path / 'other', other)), usual)
    strongest = FULLPROF['F'][0][36.6] if letter == 'F' else 71.781
    assert at(usual[0], 36.6 if letter == 'F' else 16.4) == pytest.approx(strongest, rel=1e-2)


# FullProf 8.50 draws both files, each unlike every lattice above.
@pytest.mark.parametrize('symbol', ['X -1', 'R -3:R'])
def test_a_lattice_that_is_not_read_is_refused(tmp_path, symbol):
    text = separate_phase('R', written_out=False)
    assert 'R -1 ' in text
    control = write(tmp_path / 'other', text.replace('R -1 ', f'{symbol} '))
    with pytest.raises(edi.IoError, match=re.escape(f"lattice of the magnetic phase '{symbol}'")):
        edi.Project.load(control)


# Occupancies follow the FullProf manual: a site's share of the general position (16 in I m m m,
# 8 in P m m m), and for a magnetic phase the same over its operators, centre and lattice points.
FIRST = ('Fe1', 0, 0, 0)
SECOND = ('Fe2', 1 / 2, 1 / 2, 1 / 2)
BODY_CENTRED = ('I m m m', [('Fe1', 'FE', 0, 0, 0, 0.125), ('O1', 'O', 0, 0, 0.3, 0.25)])
PRIMITIVE = (
    'P m m m',
    [
        ('Fe1', 'FE', 0, 0, 0, 0.125),
        ('Fe2', 'FE', 1 / 2, 1 / 2, 1 / 2, 0.125),
        ('O1', 'O', 0, 0, 0.3, 0.25),
    ],
)
BOTH_LISTED = ('P -1', IDENTITY, 1, [(*FIRST, 1.0, '4.000'), (*SECOND, 1.0, '4.000')])
ONE_LISTED = ('I -1', IDENTITY, 1, [(*FIRST, 1.0, '4.000')])
ONE_WITH_OPERATORS = ('I m m m', AXES, 2, [(*FIRST, 0.125, '4.000')])


@pytest.mark.parametrize(
    ('nuclear', 'magnetic', 'peak'),
    [
        pytest.param(BODY_CENTRED, ONE_LISTED, 1147.520, id='centred-crystal'),
        pytest.param(BODY_CENTRED, ONE_WITH_OPERATORS, 1147.520, id='centred-crystal-operators'),
        pytest.param(PRIMITIVE, ONE_LISTED, 691.492, id='primitive-crystal'),
    ],
)
def test_a_centred_overlay_is_the_crystal_written_out(tmp_path, nuclear, magnetic, peak):
    centred = calculated(write(tmp_path / 'centred', one_pattern(*nuclear, magnetic)))
    written = calculated(write(tmp_path / 'written', one_pattern(*nuclear, BOTH_LISTED)))
    assert_one_pattern(centred, written)
    # FullProf's strongest point.
    assert at(centred[0], 30.4) == pytest.approx(peak, rel=1e-2)


def test_an_overlay_its_crystal_cannot_hold_names_the_lattice(tmp_path):
    # The operators give the second atom's moment, which a primitive crystal holds as its own site.
    control = write(tmp_path / 'overlay', one_pattern(*PRIMITIVE, ONE_WITH_OPERATORS))
    with pytest.raises(edi.IoError, match='repeats its atoms by lattice I'):
        edi.Project.load(control)


@pytest.mark.parametrize(
    'nuclear', [BODY_CENTRED, PRIMITIVE], ids=['centred-crystal', 'primitive-crystal']
)
def test_an_overlay_listing_what_its_lattice_repeats_is_refused(tmp_path, nuclear):
    # FullProf 8.50 counts both atoms twice here: 1681.160 at 30.4 degrees for the centred crystal,
    # against 1147.520 with either form above.
    control = write(tmp_path / 'overlay', one_pattern(*nuclear, ('I -1', *BOTH_LISTED[1:])))
    with pytest.raises(edi.IoError, match='lists an atom that its lattice I already repeats'):
        edi.Project.load(control)
