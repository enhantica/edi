# SPDX-License-Identifier: BSD-3-Clause
"""FullProf files of several patterns, one switched off, with a magnetic phase of its own.

The control file is made up. Every expected value is one of the numbers written into it.
"""

import math
import re
import shutil
from pathlib import Path

import edi
import pytest

from tests.test_fullprof_mode_import import _one_phase  # noqa: PLC2701 - the same one-phase cut

_CELL = '4.000000   4.000000   4.000000  90.000000  90.000000  90.000000'
_OFF_CELL = '4.100000   4.100000   4.100000  90.000000  90.000000  90.000000'


def _profile(pattern, phase, scale, code, cell, cell_code):
    return f"""\
!-------> Profile Parameters for Pattern #   {pattern}  ----> Phase #   {phase}
!  Scale         Extinc      Bov     Str1     Str2     Str3    Strain-Model
  {scale}       0.0000   0.0000   0.0000   0.0000   0.0000       0
      {code}     0.00     0.00     0.00     0.00     0.00
!      Sig-2       Sig-1       Sig-0       Sig-Q     G-Strain     G-Size        Z0  Size-Model
     30.0000     10.0000      0.0000      0.0000      0.0000      0.0000      0.0000   0
        0.00        0.00        0.00        0.00        0.00        0.00        0.00
!      Gam-2       Gam-1       Gam-0        LStr        LSiz
      0.0000      2.0000      0.0000      0.0000      0.0000
        0.00        0.00        0.00        0.00        0.00
!     a          b         c        alpha      beta       gamma      #Cell Info
   {cell}
 {cell_code} {cell_code} {cell_code}    0.00000    0.00000    0.00000
!      Pref1      Pref2        alph0       beta0       alph1       beta1      alphQ     betaQ
    1.000000    0.000000    0.020000    0.004000    0.040000    0.050000    0.000000    0.000000
        0.00        0.00        0.00        0.00        0.00        0.00        0.00        0.00
!Absorption correction parameters
   0.00000    0.00   0.00000    0.00            ABS: ABSCOR1  ABSCOR2
"""


def _phase(irf):
    return ''.join(
        f"""\
!Irf Npr Jtyp  Nsp_Ref Ph_Shift for Pattern#  {pattern}
  {irf}   9   -1      0      0
! Pr1    Pr2    Pr3   Brind.   Rmua   Rmub   Rmuc     for Pattern#  {pattern}
  0.000  0.000  1.000  1.000  0.000  0.000  0.000
"""
        for pattern in (1, 2)
    )


_PCR = (
    """\
COMM made up
! Current global Chi2 (Bragg contrib.) =      1.000
NPATT      2       1 0 <- Flags for patterns (1:refined, 0: excluded)
W_PAT   1.000 0.000
!Nph Dum Ias Nre Cry Opt Aut
   2   0   1   0   0   0   1
!Job Npr Nba Nex Nsc Nor Iwg Ilo Res Ste Uni Cor Anm Int
  -1  13   2   1   0   1   0   0   0   0   1   0   0   0  !-> Patt#: 1
  -1  13   3   1   0   1   0   0   0   0   1   0   0   0  !-> Patt#: 2
!
!File names of data(patterns) files
first.dat
second.dat
!
!Mat Pcr NLI Rpa Sym Sho
   0   2   0  -1   0   0
!Ipr Ppl Ioc Ls1 Ls2 Ls3 Prf Ins Hkl Fou Ana
   0   2   1   0   4   0   3  10   0   0   0  !-> Patt#: 1
   0   2   1   0   4   0   3  10   0   0   0  !-> Patt#: 2
!
!  Bkpos        Wdt    Iabscor for Pattern#  1
    3000.000   20.00     2
!  Bkpos        Wdt    Iabscor for Pattern#  2
    2000.000   20.00     2
!NCY  Eps  R_at  R_an  R_pr  R_gl
 20  0.30  0.90  0.90  0.90  0.90
!    TOF-min      <Step>       TOF-max  -> Patt#: 1
  10000.0000     10.0000   30000.0000
!    TOF-min      <Step>       TOF-max  -> Patt#: 2
   5000.0000     10.0000   15000.0000
!
!2Theta/TOF/E(Kev)   Background  for Pattern#  1
     10000.0000        10.0000         41.00
     30000.0000        11.0000          0.00
!
! Excluded regions (LowT  HighT) for Pattern#  1
        0.00    11000.00
!
!2Theta/TOF/E(Kev)   Background  for Pattern#  2
      5000.0000        20.0000          0.00
     10000.0000        21.0000          0.00
     15000.0000        22.0000          0.00
!
! Excluded regions (LowT  HighT) for Pattern#  2
        0.00     6000.00
!
      4    !Number of refined parameters
!
!    Zero       Code      Dtt1      Code       Dtt2     Code  Dtt_1overd    Code 2ThetaBank -> #  1
    1.00000    0.00 10000.00000    0.00    -0.50000    0.00     0.00000    0.00    90.000
!
!    Zero       Code      Dtt1      Code       Dtt2     Code  Dtt_1overd    Code 2ThetaBank -> #  2
    2.00000    0.00  5000.00000    0.00     0.10000    0.00     0.00000    0.00    27.000
!-------------------------------------------------------------------------------
!  Data for PHASE number:   1  ==> Current R_Bragg for Pattern#  1:   1.0000
!-------------------------------------------------------------------------------
nuclear
!
!Nat Dis Ang Jbt Isy Str Furth        ATZ     Nvk More
   1   0   0   0   0   0   0         54.9380   0   0
!Contributions (0/1) of this phase to the  2 patterns
 1 1
"""
    + _phase(0)
    + """\
!
P m -3 m               <--Space group symbol
!Atom   Typ       X        Y        Z     Biso       Occ     In Fin N_t Spc /Codes
Mn     MN      0.00000  0.00000  0.00000  0.40000   0.02083   0   0   0    0
                  0.00     0.00     0.00     0.00      0.00
"""
    + _profile(1, 1, '12.50000', '11.00000', _CELL, '  21.00000')
    + _profile(2, 1, '99.00000', ' 0.00000', _OFF_CELL, '   0.00000')
    + """\
!-------------------------------------------------------------------------------
!  Data for PHASE number:   2  ==> Current R_Bragg for Pattern#  1:   1.0000
!-------------------------------------------------------------------------------
magnetic DLIM 1 1.3
!
!Nat Dis Mom Jbt Isy Str Furth        ATZ     Nvk More
   2   0   0   1  -1   0   0          0.0000   1   0
!Contributions (0/1) of this phase to the  2 patterns
 1 1
"""
    + _phase(-1)
    + """\
!
P -1                     <--Space group symbol for hkl generation
!Nsym Cen Laue MagMat
   1   1   1   1
!
SYMM x,y,z
MSYM u,v,w,0.0
!
!Atom   Typ  Mag Vek    X      Y      Z       Biso    Occ      Rx      Ry      Rz
!     Ix     Iy     Iz    beta11  beta22  beta33    MagPh
Mn1    MMN3  1  0  0.00000 0.00000 0.00000 0.50000  1.00000   0.000   0.000   2.100
                      0.00    0.00    0.00    0.00     0.00    0.00    0.00   31.00
     0.000   0.000   0.000   0.000   0.000   0.000  0.00000
      0.00    0.00    0.00    0.00    0.00    0.00     0.00
Mn2    MMN2  1  0 -0.75000 0.75000-0.25000 0.50000  1.00000   0.000   0.000  -0.500
                      0.00    0.00    0.00    0.00     0.00    0.00    0.00   31.00
     0.000   0.000   0.000   0.000   0.000   0.000  0.00000
      0.00    0.00    0.00    0.00    0.00    0.00     0.00
"""
    + _profile(1, 2, '12.50000', '11.00000', _CELL, '  21.00000')
    + _profile(2, 2, '99.00000', ' 0.00000', _OFF_CELL, '   0.00000')
    + """\
! Propagation vectors:
   0.0000000   0.0000000   0.0000000          Propagation Vector  1
    0.000000    0.000000    0.000000
!  2Th1/TOF1    2Th2/TOF2  Pattern to plot
   10000.000   30000.000       1
"""
)


def _load(folder, text=_PCR):
    # The switched-off pattern's data file is missing: nothing of that pattern is read.
    rows = [f'{10000 + 10 * i} {10 + i % 3}.0 1.0' for i in range(2001)]
    (folder / 'first.dat').write_text('\n'.join(['XYDATA', *rows]) + '\n', encoding='utf-8')
    control = folder / 'made_up.pcr'
    control.write_text(text, encoding='utf-8')
    return edi.Project.load(control)


def test_a_switched_off_pattern_is_named_and_left_out(tmp_path, capfd):
    project = _load(tmp_path)
    out = capfd.readouterr()
    assert 'pattern_2 (second.dat) is switched off in NPATT' in out.out + out.err
    (experiment,) = project.experiments
    assert experiment.name == 'pattern_1'
    assert experiment.linked_structures['nuclear'].scale.value == pytest.approx(12.5)
    # FullProf 8.50 gives an edge on a channel to the channel before it, so 11000 is fitted.
    assert [tuple(region)[:2] for region in experiment.excluded_regions] == [(0, 10990)], (
        'An exclusion that ends on a channel leaves out the channels before that one'
    )
    assert [point.intensity.value for point in experiment.background] == [10, 11]
    assert project.structures['nuclear'].cell.length_a.value == 4
    assert project.fitting_mode != 'joint'


def test_a_separate_magnetic_phase_is_read(tmp_path, capfd):
    project = _load(tmp_path)
    out = capfd.readouterr()
    assert 'DLIM' not in out.out + out.err, 'a project with no DLIM writes none'
    magnetic = project.structures['magnetic']
    sites = magnetic.atom_sites
    assert [(s.id, s.type_symbol) for s in sites] == [('Mn1', 'Mn3+'), ('Mn2', 'Mn2+')]
    assert [s.fract_x.value for s in sites] == [0, -0.75]
    assert [s.fract_z.value for s in sites] == [0, -0.25]
    moments = magnetic.atom_site_moment
    assert [m.crystalaxis_z.value for m in moments] == [2.1, -0.5]
    assert magnetic.scattering_lengths_fm == {'Mn3+': 0, 'Mn2+': 0}
    link = project.experiments[0].linked_structures['magnetic']
    assert link.scale.value == pytest.approx(12.5)
    # DLIM 1 1.3: the lower d of the phase's reflections in pattern 1, set by hand.
    assert link.magnetic_d_min_mode == 'manual', 'DLIM sets the link to Manual'
    assert link.magnetic_d_min == pytest.approx(1.3), 'with the DLIM d'
    assert project.experiments[0].linked_structures['nuclear'].magnetic_d_min_mode == 'auto', (
        'the nuclear link stays Auto'
    )
    # One codeword is one parameter: the second moment, the second scale and cell follow the first.
    assert moments[0].crystalaxis_z.free
    assert not moments[1].crystalaxis_z.free
    moments[0].crystalaxis_z.value = 2.2
    project.analysis.calculate()
    assert moments[1].crystalaxis_z.value == pytest.approx(-0.4)


@pytest.mark.parametrize(
    ('old', 'new', 'why'),
    [
        (
            '   0.0000000   0.0000000   0.0000000 ',
            '   0.5000000   0.0000000   0.0000000 ',
            'vector',
        ),
        ('MSYM u,v,w,0.0', 'MSYM u,v,w,0.5', 'operator phase'),
        ('Mn1    MMN3  1 ', 'Mn1    MMN3  2 ', 'magnetic operator'),
    ],
)
def test_what_the_phase_cannot_hold_is_refused(tmp_path, old, new, why):
    assert old in _PCR
    with pytest.raises(edi.IoError, match=re.compile(why)):
        _load(tmp_path, _PCR.replace(old, new))


@pytest.mark.parametrize(
    'limit', ['DLIM 1 -1.3', 'DLIM 0 1.3', 'DLIM 1.5 1.3', 'DLIM 1', 'DLIM 1 x']
)
def test_a_malformed_d_limit_is_refused(tmp_path, limit):
    with pytest.raises(edi.IoError, match='DLIM needs a pattern number and a positive d'):
        _load(tmp_path, _PCR.replace('magnetic DLIM 1 1.3', f'magnetic {limit}'))


def test_the_d_limit_is_saved_and_read_back(tmp_path):
    project = _load(tmp_path)
    project.save_as(tmp_path / 'saved')
    link = edi.Project.load(tmp_path / 'saved').experiments[0].linked_structures['magnetic']
    assert link.magnetic_d_min_mode == 'manual', 'a COMMANDS DLIM sets the link to Manual'
    assert link.magnetic_d_min == pytest.approx(1.3), 'with the DLIM d'


def test_python_switches_the_d_limit(tmp_path):
    project = _load(tmp_path)
    link = project.experiments[0].linked_structures['magnetic']
    link.magnetic_d_min = None
    assert link.magnetic_d_min_mode == 'auto', 'None returns the link to Auto'
    link.magnetic_d_min = 0.9
    assert (link.magnetic_d_min_mode, link.magnetic_d_min) == ('manual', pytest.approx(0.9)), (
        'setting a d makes the link Manual'
    )
    with pytest.raises(ValueError, match='positive d'):
        link.magnetic_d_min = -1.0
    link.magnetic_d_min_mode = 'full'
    assert (link.magnetic_d_min_mode, link.magnetic_d_min) == ('full', None), 'Full sets no d'
    project.save_as(tmp_path / 'full')
    saved = edi.Project.load(tmp_path / 'full').experiments[0].linked_structures['magnetic']
    assert saved.magnetic_d_min_mode == 'full', 'Full is saved and read back'
    with pytest.raises(ValueError, match='expected auto, manual or full'):
        link.magnetic_d_min_mode = 'sometimes'


def test_the_d_limit_is_written_back_to_fullprof(tmp_path):
    project = _load(tmp_path)
    project._export_project('FullProf', tmp_path / 'out')
    text = (tmp_path / 'out' / 'project.pcr').read_text(encoding='utf-8')
    assert re.search(r'(?m)^magnetic\b.* DLIM 1 1\.3$', text), (
        'export writes DLIM back for the manual link'
    )


_WISH = (
    Path(__file__).resolve().parents[3]
    / 'tests'
    / 'fixtures'
    / 'projects'
    / 'pd-neut-tof_ho2bacuo5-wish'
    / 'fullprof'
)


def _wish(folder, *, keep_limits=True):
    # The magnetic phase alone, as the mode-import test opens it: the whole two-phase file is
    # refused on a separate count (its phases vary one peak coefficient independently).
    source = folder / 'source.pcr'
    lines = (_WISH / 'Ho2BaCuO5_1p5K_modes.pcr').read_text(encoding='utf-8').splitlines()
    if not keep_limits:
        lines = [line for line in lines if not line.startswith('DLIM ')]
    source.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return edi.Project.load(str(_one_phase(source, folder)))


def test_dlim_in_a_commands_block_limits_each_pattern(tmp_path):
    # The shipped file's magnetic phase: COMMANDS ... DLIM 1 0.6 DLIM 2 0.64 DLIM 3 0.7 DLIM 4 0.8.
    project = _wish(tmp_path)
    links = [experiment.linked_structures['Ho2BaCuO5'] for experiment in project.experiments]
    assert [link.magnetic_d_min_mode for link in links] == ['manual'] * 4, (
        "each pattern's DLIM sets its link Manual"
    )
    assert [link.magnetic_d_min for link in links] == pytest.approx([0.6, 0.64, 0.7, 0.8]), (
        "with that pattern's d"
    )


def test_a_phase_without_dlim_stays_auto(tmp_path):
    project = _wish(tmp_path, keep_limits=False)
    for experiment in project.experiments:
        for link in experiment.linked_structures:
            assert link.magnetic_d_min_mode == 'auto', 'a link with no DLIM stays Auto'


_CLI = Path(__file__).resolve().parents[3] / 'tests' / 'fixtures' / 'projects'


def _example(folder, name):
    shutil.copytree(_CLI / name / 'project', folder / name)
    return folder / name


def test_a_single_crystal_takes_no_d_limit(tmp_path):
    folder = _example(tmp_path, 'sc-neut-cwl_cosio-heidi')
    project = edi.Project.load(folder)  # held: a link left by its project has no experiment
    link = project.experiments['heidi_2k5'].linked_structures['cosio_2k5']
    assert link.magnetic_d_min is None, (
        'a single crystal shows no d'
    )  # its measured reflections are what it calculates
    for mode in ('manual', 'full'):
        with pytest.raises(ValueError, match='powder patterns'):
            link.magnetic_d_min_mode = mode
    with pytest.raises(ValueError, match='powder patterns'):
        link.magnetic_d_min = 1.0
    assert link.magnetic_d_min_mode == 'auto', 'a single crystal stays Auto'
    # A file saying otherwise is refused, not reopened as Auto.
    path = folder / 'experiments' / 'heidi_2k5.edi'
    text = path.read_text(encoding='utf-8')
    old = '_linked_structure.scale\ncosio_2k5 10()\n'
    assert old in text, 'the fixture holds the line it edits'
    path.write_text(
        text.replace(
            old,
            '_linked_structure.scale\n_linked_structure.magnetic_d_min_mode\n'
            '_linked_structure.magnetic_d_min\ncosio_2k5 10() full .\n',
        ),
        encoding='utf-8',
    )
    with pytest.raises(edi.IoError, match='powder patterns'):
        edi.Project.load(folder)


def _curve(experiment):
    """The calculated curve, its excluded points (NaN) spelled out so they compare equal."""
    return [repr(float(y)) for y in experiment.data.intensity_calc]


def test_manual_with_nothing_derived_starts_from_the_measured_range(tmp_path):
    # Co2+ with a free dipole coefficient: Auto derives no d and leaves nothing out, its lower
    # lobe included. Switching to Manual must keep exactly that pattern.
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_cosio-d20_2k'))
    experiment = project.experiments[0]
    link = experiment.linked_structures['cosio']
    assert (link.magnetic_d_min_mode, link.magnetic_d_min) == ('auto', None), (
        'Co2+ Auto derives no d and cuts nothing'
    )
    project.analysis.calculate()
    auto = _curve(experiment)
    link.magnetic_d_min_mode = 'manual'
    # At or just below the smallest d of the measured range, lambda / (2 sin theta) at the
    # largest 2theta, where the calculation's tails start.
    largest = max(experiment.data.two_theta)
    smallest = 1.87 / (2 * math.sin(math.radians(largest / 2)))
    assert 0.9 * smallest < link.magnetic_d_min <= smallest * (1 + 1e-9), (
        'Manual starts at the generator span, just below the smallest measured d'
    )
    assert link.magnetic_d_min_mode == 'manual', 'the mode is Manual'
    project.analysis.calculate()
    assert _curve(experiment) == auto, 'switching to Manual keeps the pattern'


def test_manual_starts_from_the_automatic_d_and_keeps_its_pattern(tmp_path):
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic'))
    experiment = project.experiments[0]
    link = experiment.linked_structures['nio']
    shown = link.magnetic_d_min
    project.analysis.calculate()
    auto = _curve(experiment)
    rows = list(experiment.refln.f_m_perp_squared_calc)
    link.magnetic_d_min_mode = 'manual'
    if shown is not None:  # else it starts from the generated range, as above
        assert link.magnetic_d_min == shown, 'Manual starts from the shown automatic d'
    project.analysis.calculate()
    assert _curve(experiment) == auto, 'switching to Manual keeps the pattern'
    assert list(experiment.refln.f_m_perp_squared_calc) == rows, 'and the reflection list'


def _magnetic_rows(project):
    project.analysis.calculate()
    (experiment,) = project.experiments
    return sum(1 for value in experiment.refln.f_m_perp_squared_calc if value > 0)


def _state(link, state):
    mode, d = state
    if mode == 'manual':
        link.magnetic_d_min = d
    else:
        link.magnetic_d_min_mode = mode


def test_every_mode_change_reaches_the_reflection_list(tmp_path):
    folder = _example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic')
    states = [
        ('auto', None),
        ('manual', 1.2),
        ('manual', 1.5),
        ('full', None),
        ('manual', 1.2),
        ('auto', None),
        ('full', None),
        ('auto', None),
    ]
    expected = {}
    for state in set(states):
        fresh = edi.Project.load(folder)
        _state(fresh.experiments[0].linked_structures['nio'], state)
        expected[state] = _magnetic_rows(fresh)
    assert expected['manual', 1.5] < expected['manual', 1.2] < expected['full', None], (
        'a larger d keeps fewer magnetic rows'
    )
    project = edi.Project.load(folder)
    link = project.experiments[0].linked_structures['nio']
    for state in states:
        _state(link, state)
        assert _magnetic_rows(project) == expected[state], state


def test_below_min_d_a_nuclear_reflection_has_no_magnetic_part(tmp_path):
    # NiO scatters from its nuclei too: below a manual d its nuclear reflections stay, with no
    # magnetic part.
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic'))
    project.experiments[0].linked_structures['nio'].magnetic_d_min = 1.5
    project.analysis.calculate()
    refln = project.experiments[0].refln
    below = [i for i, d in enumerate(refln.d_spacing) if d < 1.5]
    assert below, 'reflections below the d are listed'
    assert any(refln.f_squared_total_calc[i] > 0 for i in below), 'they keep their nuclear part'
    assert all(refln.f_m_perp_squared_calc[i] == 0 for i in below), 'they have no magnetic part'
    assert any(
        m > 0 for d, m in zip(refln.d_spacing, refln.f_m_perp_squared_calc, strict=True) if d > 1.5
    ), 'above the d the magnetic part stays'


def test_the_magnetic_reflection_count_follows_the_mode(tmp_path):
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic'))
    link = project.experiments[0].linked_structures['nio']
    counts = {}
    for state in [('auto', None), ('full', None), ('manual', 1.2), ('manual', 1.5)]:
        _state(link, state)
        counts[state] = link.magnetic_reflections
    assert 0 < counts['manual', 1.5] < counts['manual', 1.2] < counts['full', None], (
        'a larger d keeps fewer, Full keeps most'
    )
    # A d below every painted line keeps every one, as Full does.
    link.magnetic_d_min = 0.01
    assert link.magnetic_reflections == counts['full', None], (
        'a d below every painted line keeps all'
    )


def test_a_disabled_link_counts_no_reflections(tmp_path):
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic'))
    link = project.experiments[0].linked_structures['nio']
    assert link.magnetic_reflections > 0, 'an enabled link counts'
    link.enabled = False
    assert link.magnetic_reflections == 0, 'a disabled link counts nothing'


def _one_line(project, link, d_low, d_high):
    """Whether the pattern paints the magnetic lines between d_low and d_high, and the count's say.

    A manual d just below them keeps them and one just above cuts them, so the calculated curve
    changes at an included point exactly when the pattern paints them there.
    """
    experiment = project.experiments[0]
    link.magnetic_d_min = d_low
    project.analysis.calculate()
    kept, with_lines = link.magnetic_reflections, _curve(experiment)
    link.magnetic_d_min = d_high
    project.analysis.calculate()
    cut, without = link.magnetic_reflections, _curve(experiment)
    return with_lines != without, kept - cut


def _rows_between(project, link, d_low, d_high):
    """The magnetic rows the reflection list holds between the two d, with nothing excluded."""
    link.magnetic_d_min_mode = 'full'
    project.analysis.calculate()
    refln = project.experiments[0].refln
    return sum(
        1
        for d, m in zip(refln.d_spacing, refln.f_m_perp_squared_calc, strict=True)
        if d_low < d < d_high and m > 0
    )


def test_an_interior_exclusion_over_a_line_leaves_it_out_of_the_count(tmp_path):
    # NiO's magnetic line at d = 1.4114 Å (2θ = 82.98° at 1.87 Å) has no other reflection
    # within 4°. An excluded region inside the range keeps both of its ends.
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic'))
    experiment = project.experiments[0]
    link = experiment.linked_structures['nio']
    rows = _rows_between(project, link, 1.40, 1.42)
    assert rows > 0, 'the line has magnetic rows'
    assert _one_line(project, link, 1.40, 1.42) == (True, rows), (
        'with nothing excluded the line is painted and counted'
    )
    # ±4° leaves its tails on included points: still painted, still counted.
    experiment.excluded_regions = [(78.975, 86.975)]
    assert _one_line(project, link, 1.40, 1.42) == (True, rows), (
        'tails on included points: painted and counted'
    )
    # ±6° covers its whole window.
    experiment.excluded_regions = [(76.975, 88.975)]
    assert _one_line(project, link, 1.40, 1.42) == (False, 0), (
        'a whole window excluded: neither painted nor counted'
    )


def test_a_special_row_centred_outside_the_range_counts_where_it_paints(tmp_path):
    # Ho2BaCuO5's (0 1 0), magnetic only, has its own special row on WISH: a time-of-flight
    # offset of 406.912 us and a broad Lorentzian. With the range ending 100 us before its
    # centre, its window still reaches the data. The regions are those of this bank alone.
    project = edi.Project.load(_example(tmp_path, 'pd-neut-tof_ho2bacuo5-wish'))
    experiment = project.experiments['wish_2_9']
    link = experiment.linked_structures['Ho2BaCuO5']
    d = 5.6541  # b of the cell
    # The calibration of wish.edi: offset, linear and quadratic terms, plus the row's offset.
    centre = -26.2496 + 10413.4 * d + 0.73335 * d * d + 406.912
    rows = _rows_between(project, link, 5.60, 5.70)
    assert rows > 0, 'the line has magnetic rows'
    assert _one_line(project, link, 5.60, 5.70) == (True, rows), (
        "with the bank's exclusions the line is painted and counted"
    )
    experiment.excluded_regions = [(0.0, 12000.0), (centre - 100.0, 300000.0)]
    assert _one_line(project, link, 5.60, 5.70) == (True, rows), (
        'centre outside the range, window reaching data: painted and counted'
    )
    # Its broad Lorentzian reaches far: 4 ms before the centre it still paints and counts.
    experiment.excluded_regions = [(0.0, 12000.0), (centre - 4000.0, 300000.0)]
    assert _one_line(project, link, 5.60, 5.70) == (True, rows), (
        'its broad tail still reaches data: painted and counted'
    )
    # 20 ms before the centre nothing of it is left on a point.
    experiment.excluded_regions = [(0.0, 12000.0), (centre - 20000.0, 300000.0)]
    assert _one_line(project, link, 5.60, 5.70) == (False, 0), (
        'the whole window excluded: neither painted nor counted'
    )


def test_a_time_of_flight_window_wholly_excluded_is_not_counted(tmp_path):
    # wish_2_9 with 30000-90000 us excluded keeps data on both sides. The time-of-flight plan
    # still generates peaks on the raw grid, but nothing in this window is calculated.
    project = edi.Project.load(_example(tmp_path, 'pd-neut-tof_ho2bacuo5-wish'))
    experiment = project.experiments['wish_2_9']
    link = experiment.linked_structures['Ho2BaCuO5']
    lines = {
        'the (0 1 0) special row, centred near 59283 us': (5.60, 5.70),
        'an ordinary row, centred near 63300 us': (6.06, 6.10),
    }
    rows = {name: _rows_between(project, link, *between) for name, between in lines.items()}
    for name, between in lines.items():
        assert rows[name] > 0, name
        assert _one_line(project, link, *between) == (True, rows[name]), name
    experiment.excluded_regions = [(0.0, 12000.0), (30000.0, 90000.0), (133000.0, 300000.0)]
    for name, between in lines.items():
        assert _one_line(project, link, *between) == (False, 0), name


def test_a_phase_with_zero_scale_counts_no_reflections(tmp_path):
    project = edi.Project.load(_example(tmp_path, 'pd-neut-cwl_nio-d20_synthetic'))
    link = project.experiments[0].linked_structures['nio']
    link.magnetic_d_min_mode = 'full'
    assert link.magnetic_reflections > 0, 'an enabled phase counts'
    link.scale.value = 0.0
    assert link.magnetic_reflections == 0, 'a zero scale counts nothing'
