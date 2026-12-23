# SPDX-License-Identifier: BSD-3-Clause
"""What the FullProf import refuses in a phase, where it points, and which refusal comes first.

Each case takes a shipped control file that imports as it is, changes the named fields by hand and
expects the refusal with the line of the file it points to. What is refused follows from the
meaning of the changed field in FullProf's manual (Str=3 is the generalised strain, Jbt=3 needs
Irf=2, an occupancy is not negative). The wording and the line are a pin of today's output.

The control is copied without its data, so an import that passed the phase would report the missing
data file instead.
"""

from pathlib import Path
from re import escape
from shutil import copyfile

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
REFERENCES = ROOT / 'knowledge/verification/fullprof'
FIXTURES = ROOT / 'tests/fixtures'
BROADENING = FIXTURES / 'sample_broadening/fullprof'

# Constant wavelength: two phases with Npr=5, one with Npr=7, one with tensors, and two patterns.
TWO_PHASES = REFERENCES / 'pd-neut-cwl_yalo3-al2o3-spodi/fixed.pcr'
TCH = REFERENCES / 'pd-neut-cwl_pbso4_basic/pbso4.pcr'
TENSORS = REFERENCES / 'pd-neut-cwl_y2o3_beta-adp/y2o3.pcr'
TWO_PATTERNS = REFERENCES / 'pd-neut-xray-cwl_pbso4-d1a-lab/fixed.pcr'
PLATELET = BROADENING / 'platelet/platelet.pcr'
CRYSTAL = FIXTURES / 'single_crystal/fullprof/sc-neut-cwl_pr2nio4_basic/prnio.pcr'
# Time of flight: one phase, one with a size model, and a magnetic phase with special reflections.
TOF = REFERENCES / 'pd-neut-tof_si-sepd/fixed.pcr'
TOF_PLATELET = BROADENING / 'tof_platelet/tof_platelet.pcr'
WISH = FIXTURES / 'symmetry_mode_fitting/wish/source/Ho2BaCuO5_1p5K_modes.pcr'

NOT_THIS_TYPE = 'Unsupported FullProf phase type, symmetry operators or propagation vectors'
NEEDS_INTENSITIES = 'FullProf profile matching with constant relative intensities (Jbt=3) needs'
MASS_CONFLICT = 'FullProf occupancy normalization conflicts with the phase mass'
TWO_SIZES = 'has both the quadratic size (Str) and a Size-Model; EDI reads one size model'

# Name, control, {line: new text, or {field from 0: new value}}, line of the refusal, its text.
# Lines are those of the shipped file, counted from 1.
ONE_FAULT = [
    # The phase's title and its row of options.
    ('no-name', TWO_PHASES, {51: 'Name:'}, 49, 'Missing FullProf phase name'),
    ('str-3', TWO_PHASES, {54: {9: '3'}}, 53, "FullProf's generalised strain (Str=3, STR4-STR15)"),
    ('jbt-4', TWO_PHASES, {54: {6: '4'}}, 53, NOT_THIS_TYPE),
    ('own-operators', TWO_PHASES, {54: {8: '1'}}, 53, NOT_THIS_TYPE),
    ('propagation-vector', TWO_PHASES, {54: {12: '1'}}, 53, NOT_THIS_TYPE),
    ('second-phase', TWO_PHASES, {82: {8: '1'}}, 81, NOT_THIS_TYPE),
    ('distances', TWO_PHASES, {54: {1: '1'}}, 53, 'FullProf restrained phases need manual'),
    ('angles', TWO_PHASES, {54: {2: '1'}}, 53, 'FullProf restrained phases need manual'),
    # The reflections of the phase.
    ('jbt-3-irf-0', TWO_PHASES, {54: {6: '3'}}, 53, NEEDS_INTENSITIES),
    (
        'jbt-2-irf-3',
        TWO_PHASES,
        {82: {6: '2', 7: '3'}},
        81,
        'Unsupported FullProf reflection file for a profile-matching phase',
    ),
    (
        'list-with-atoms',
        TWO_PHASES,
        {54: {6: '2', 7: '1'}},
        53,
        'EDI reads a FullProf phase with a reflection list (Irf=1) without atoms',
    ),
    (
        'list-for-one-pattern',
        TWO_PATTERNS,
        {69: {3: '2'}, 73: {0: '1'}},
        68,
        "FullProf phase 'pbso4' lists its reflections (Irf=1) for some patterns only",
    ),
    (
        'pattern-irf-2',
        TWO_PATTERNS,
        {73: {0: '2'}},
        72,
        'Unsupported FullProf phase-specific reflections',
    ),
    (
        'cw-special-reflection',
        TWO_PATTERNS,
        {77: {3: '1'}},
        76,
        'Unsupported FullProf special reflections of a constant-wavelength pattern',
    ),
    # The symmetry and the atoms. A refusal after the codes are read points to the codes.
    ('space-group', TWO_PHASES, {57: 'P 9 9 9'}, 57, 'Unsupported FullProf space group P 9 9 9'),
    ('short-atom', TWO_PHASES, {59: 'Al1 AL 0 0 0.33 0.5 0.3 0 0'}, 59, 'Incomplete FullProf'),
    ('occupancy', TWO_PHASES, {59: {6: '-0.3'}}, 60, 'Negative FullProf site occupancy for Al1'),
    ('atom-model', TWO_PHASES, {59: {9: '4'}}, 60, 'Unsupported FullProf atom model N_t=4'),
    # The aluminium site has 12 of 36 positions: 0.5 is 0.5 x 36 / 12 = 1.5 atoms on a site.
    ('overfull-site', TWO_PHASES, {59: {6: '0.5'}}, 53, MASS_CONFLICT),
    # Twice the silicon and twice the mass: the mass says that the site really holds two atoms.
    ('overfull-mass', TOF, {42: {11: '449.376'}, 47: {6: '0.08334'}}, 41, MASS_CONFLICT),
    (
        'mag-only',
        TWO_PHASES,
        {51: 'Al2O3 MAG_ONLY'},
        53,
        'FullProf MAG_ONLY requires a combined magnetic phase',
    ),
    (
        'moment-vector',
        WISH,
        {316: {3: '1'}},
        317,
        'Magnetic propagation vector needs a non-collinear conversion',
    ),
    # What the patterns of a phase share.
    ('contribution-2', TWO_PATTERNS, {71: '1 2'}, 68, 'Invalid FullProf phase contributions'),
    ('two-cells', TWO_PATTERNS, {115: {0: '8.5'}}, 107, 'EDI shares one cell across the'),
    ('two-overall-b', TWO_PATTERNS, {109: {2: '0.5'}}, 107, 'FullProf overall B factor differs'),
    (
        'one-block-too-many',
        TWO_PHASES,
        {108: '! Profile Parameters for Pattern # 2'},
        81,
        'Unexpected FullProf phase profile block',
    ),
    (
        'overall-b-of-tensors',
        TENSORS,
        {74: {2: '0.5'}},
        53,
        'FullProf overall B with anisotropic displacement needs a tensor conversion',
    ),
    (
        'overall-b-and-biso-vary',
        TCH,
        {31: {0: '2'}, 57: {3: '21'}, 69: {2: '11'}},
        40,
        'FullProf overall B and a site Biso both vary',
    ),
    # Preferred orientation: with Nor=0, along no direction, and on time of flight.
    ('texture', TWO_PHASES, {74: {0: '0.5'}}, 63, 'Unsupported FullProf preferred orientation'),
    (
        'texture-axis',
        TWO_PHASES,
        {5: {6: '1'}, 54: {5: '0'}, 74: {0: '0.5'}},
        63,
        'FullProf preferred orientation has a zero direction',
    ),
    ('tof-texture', TOF, {63: {0: '0.5'}}, 49, 'Unsupported FullProf preferred orientation'),
    # The profile of a constant-wavelength pattern.
    ('size-and-model', PLATELET, {41: {9: '2'}}, 66, f"FullProf phase 'PbSO4' {TWO_SIZES}"),
    (
        'x-and-stephens',
        TCH,
        {41: {9: '1'}, 71: {3: '0.1'}},
        66,
        "FullProf X of phase 'PbSO4' beside its Stephens strain is not read",
    ),
    (
        'y-and-lorsiz-vary',
        TCH,
        {31: {0: '2'}, 72: {4: '11', 6: '21'}},
        66,
        "FullProf varies both Y and LorSiz of phase 'PbSO4'",
    ),
    (
        'gausiz-and-quadratic',
        TCH,
        {41: {9: '2'}, 71: {5: '0.1'}},
        66,
        "FullProf GauSiz of phase 'PbSO4' beside its quadratic size is not read",
    ),
    # The profile of a time-of-flight pattern. Three of these refusals name no line.
    ('tof-size-and-model', TOF_PLATELET, {33: {9: '2'}}, 46, f"phase 'LaMnO3' {TWO_SIZES}"),
    (
        'tof-size-and-quadratic',
        TOF,
        {42: {9: '2'}, 54: {5: '1.5'}},
        49,
        "FullProf isotropic size of phase 'si' beside its quadratic size is not read",
    ),
    ('absorption', TOF, {66: '0 0 0 ABS:'}, None, 'Incomplete FullProf TOF absorption row'),
    (
        'too-few-special-rows',
        WISH,
        {292: {3: '3'}},
        639,
        'FullProf special reflections end before their count',
    ),
    (
        'short-special-row',
        WISH,
        {659: '1 2 1 0 2090.311 661 0 0 0'},
        None,
        'Incomplete FullProf special reflection row',
    ),
    (
        'special-of-a-vector',
        WISH,
        {659: {3: '1'}},
        None,
        'Unsupported FullProf special reflection of a propagation vector',
    ),
    # The block of a single crystal.
    (
        'half-wavelength',
        CRYSTAL,
        {62: '0.01'},
        61,
        'FullProf single-crystal lambda/2 contamination needs a harmonic correction',
    ),
    (
        'extinction-law',
        CRYSTAL,
        {56: {0: '0.1', 7: '3'}},
        49,
        'Unsupported FullProf single-crystal extinction law',
    ),
    (
        'chi-squared-weights',
        CRYSTAL,
        {
            21: {14: '1'},
            22: '!Jvi Jdi Hel Sol Mom Ter  Brind   RMua    RMub    RMuc',
            23: '0 0 0 0 0 0 1 0 0 1',
        },
        22,
        'Unsupported FullProf chi-squared weighting of single-crystal datasets',
    ),
]

# Two faults in one phase: the refusal is that of the check that comes first.
TWO_FAULTS = [
    ('str-3-and-distances', TWO_PHASES, {54: {1: '1', 9: '3'}}, 53, "FullProf's generalised"),
    ('operators-and-distances', TWO_PHASES, {54: {1: '1', 8: '1'}}, 53, NOT_THIS_TYPE),
    ('intensities-and-distances', TWO_PHASES, {54: {1: '1', 6: '3'}}, 53, NEEDS_INTENSITIES),
    (
        'space-group-and-occupancy',
        TWO_PHASES,
        {57: 'P 9 9 9', 59: {6: '-0.3'}},
        57,
        'Unsupported FullProf space group P 9 9 9',
    ),
    (
        'negative-and-overfull',
        TWO_PHASES,
        {59: {6: '0.5'}, 61: {6: '-0.5'}},
        62,
        'Negative FullProf site occupancy for O1',
    ),
    ('overfull-and-mag-only', TWO_PHASES, {51: 'A MAG_ONLY', 59: {6: '0.5'}}, 53, MASS_CONFLICT),
    (
        'cell-and-overall-b',
        TWO_PATTERNS,
        {109: {2: '0.5'}, 115: {0: '8.5'}},
        107,
        'EDI shares one cell across the experiments of a structure',
    ),
    (
        'texture-and-lorsiz',
        TCH,
        {31: {0: '2'}, 72: {4: '11', 6: '21'}, 77: {0: '0.5'}},
        66,
        'Unsupported FullProf preferred orientation',
    ),
    (
        'x-and-lorsiz',
        TCH,
        {31: {0: '2'}, 41: {9: '1'}, 71: {3: '0.1'}, 72: {4: '11', 6: '21'}},
        66,
        "FullProf X of phase 'PbSO4' beside its Stephens strain is not read",
    ),
    # Str=-1 is both forms, and the file holds the rows of neither.
    (
        'tof-size-and-missing-rows',
        TOF,
        {42: {9: '-1'}, 54: {5: '1.5'}},
        49,
        "FullProf isotropic size of phase 'si' beside its quadratic size is not read",
    ),
]


def _changed(folder, source, changes):
    lines = source.read_text(encoding='utf-8').splitlines()
    for line, change in changes.items():
        if isinstance(change, str):
            lines[line - 1] = change
            continue
        fields = lines[line - 1].split()
        for field, value in change.items():
            fields[field] = value
        lines[line - 1] = ' '.join(fields)
    control = folder / source.name
    control.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return control


def _refuses(folder, source, changes, line, message):
    control = _changed(folder, source, changes)
    place = control.name if line is None else f'{control.name}:{line}'
    pattern = escape(f'{place}: ') + '.*' + escape(message)
    with pytest.raises((ValueError, RuntimeError), match=pattern):
        edi.Project.load(control)


@pytest.mark.parametrize(
    ('source', 'changes', 'line', 'message'),
    [case[1:] for case in ONE_FAULT],
    ids=[case[0] for case in ONE_FAULT],
)
def test_a_phase_is_refused_at_its_line(tmp_path, source, changes, line, message):
    _refuses(tmp_path, source, changes, line, message)


@pytest.mark.parametrize(
    ('source', 'changes', 'line', 'message'),
    [case[1:] for case in TWO_FAULTS],
    ids=[case[0] for case in TWO_FAULTS],
)
def test_the_first_of_two_faults_is_reported(tmp_path, source, changes, line, message):
    _refuses(tmp_path, source, changes, line, message)


def test_whole_number_occupancies_move_into_the_scale(tmp_path):
    # Every occupancy of YAlO3 times four. All four sites then hold 4 atoms, which only a common
    # factor explains. A structure factor is linear in the occupancies: the scale takes 4**2.
    changes = {87: {6: '2'}, 89: {6: '2'}, 91: {6: '2'}, 93: {6: '4'}}
    control = _changed(tmp_path, TWO_PHASES, changes)
    copyfile(TWO_PHASES.with_suffix('.dat'), tmp_path / 'fixed.dat')
    project = edi.Project.load(control)
    occupancies = [site.occupancy.value for site in project.structures[1].atom_sites]
    assert occupancies == pytest.approx([1, 1, 1, 1]), 'Each site is full once.'
    scales = [link.scale.value for link in project.experiments[0].linked_structures]
    assert scales == pytest.approx([0.1890713, 27.89635 * 16]), (
        'The common factor of one phase goes into the scale of that phase alone.'
    )


def test_the_phase_mass_settles_the_factor_of_a_single_site(tmp_path):
    # Silicon with twice its atoms on the one site. ATZ stays the mass of 8 atoms, 8 x 28.086 =
    # 224.688, so half of the atoms belong to the scale. The file's 0.04167 is 1.00008 atoms.
    control = _changed(tmp_path, TOF, {47: {6: '0.08334'}})
    copyfile(TOF.with_suffix('.dat'), tmp_path / 'fixed.dat')
    project = edi.Project.load(control)
    site = project.structures[0].atom_sites[0]
    assert site.occupancy.value == pytest.approx(0.04167 * 24), 'The site is full once.'
    scale = project.experiments[0].linked_structures[0].scale.value
    assert scale == pytest.approx(383.1044 * 4), 'The factor of two enters the scale squared.'
