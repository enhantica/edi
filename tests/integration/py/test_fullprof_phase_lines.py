# SPDX-License-Identifier: BSD-3-Clause
"""The lines of a phase in an exported FullProf project, against the rules of its file format.

The size models come from control files that FullProf itself has read: importing one and exporting
it again must give back the numbers of its size lines. The other expected rows are written by hand
from the order of the fields in the FullProf manual.
"""

import re
from pathlib import Path
from shutil import copyfile

import edi
import pytest

from tests.fixtures.project_exports import powder, surface

ROOT = Path(__file__).resolve().parents[3]
BROADENING = ROOT / 'tests/fixtures/sample_broadening/fullprof'
PATTERN = ROOT / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic/pbso4.dat'

ORIENTATION = """loop_
_preferred_orientation.structure_id
_preferred_orientation.march_r
_preferred_orientation.index_h
_preferred_orientation.index_k
_preferred_orientation.index_l
_preferred_orientation.march_random_fract
salt 0.8 1 0 0 0.15
"""


def _after(lines, heading):
    """The fields of every row that follows a heading; blanks in the heading do not count."""
    wanted = heading.split()
    return [
        lines[i + 1].split()
        for i, line in enumerate(lines)
        if line.startswith('!') and line[1:].split()[: len(wanted)] == wanted
    ]


def _numbers(row):
    return [float(field) for field in row]


def _size_rows(lines):
    """The headings of the size lines, and the values below them in one list."""
    headings, values = [], []
    for i, line in enumerate(lines):
        words = line[1:].split()
        if line.startswith('!') and words and re.fullmatch(r'[YK]\d\d[+-]?|SZ1', words[0]):
            headings.append(words)
            values += _numbers(lines[i + 1].split())
    return headings, values


def _control(tmp_path, case):
    """A control file with its Y set to 0, so that its size model is the phase's only size."""
    lines = (BROADENING / case / f'{case}.pcr').read_text(encoding='utf-8').splitlines()
    row = next(i for i, line in enumerate(lines) if line[1:].split()[:3] == ['U', 'V', 'W']) + 1
    fields = lines[row].split()
    fields[4] = '0'
    lines[row] = ' '.join(fields)
    source = tmp_path / f'{case}.pcr'
    source.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    copyfile(PATTERN, tmp_path / 'pbso4.dat')
    return source, lines


def _exported(project, output):
    path = Path(project.export('FullProf', output, fixed=True))
    return path.read_text(encoding='utf-8').splitlines()


@pytest.mark.parametrize(
    'case',
    [
        'harmonic',
        *(f'harmonic_{number}' for number in (15, 16, 17, 19, 20, 21, 22)),
        'quadratic',
        'quadratic_cross',
        'platelet',
        'needle',
    ],
)
def test_size_model_lines_give_back_the_numbers_of_their_control_file(tmp_path, case):
    source, control = _control(tmp_path, case)
    lines = _exported(edi.Project.load(source), tmp_path / 'out')
    headings, values = _size_rows(control)
    written_headings, written_values = _size_rows(lines)
    assert written_headings == headings
    assert written_values == pytest.approx(values, rel=1e-9, abs=1e-9)
    # The width row ends with LorSiz and the number of the size model.
    (widths,), (written,) = _after(control, 'U V W X Y'), _after(lines, 'U V W X Y')
    assert _numbers(written) == pytest.approx(_numbers(widths), rel=1e-9, abs=1e-9)
    # Str is 2 for the quadratic size. The two layouts of this row have it in different columns.
    (options,), (written,) = _after(control, 'Nat Dis Ang Pr1'), _after(lines, 'Nat Dis Ang Jbt')
    assert float(written[5]) == float(options[9])
    vectors = _after(lines, 'Platelet-Needle vector')
    assert vectors == ([['0', '0', '1']] if case in {'platelet', 'needle'} else [])


# The messages of the refusals below are pins of today's output.
def test_a_size_with_a_gaussian_part_is_refused(tmp_path):
    source, _ = _control(tmp_path, 'platelet')
    project = edi.Project.load(source)
    next(iter(project.experiments[0].microstructure)).size_mixing = 0.5
    with pytest.raises((RuntimeError, ValueError), match='size is wholly Lorentzian'):
        project.export('FullProf', tmp_path / 'out')
    assert not (tmp_path / 'out').exists()


def test_one_free_harmonic_of_a_turned_pair_is_refused(tmp_path):
    source, _ = _control(tmp_path, 'harmonic_15')
    project = edi.Project.load(source)
    rows = project.experiments[0].microstructure_size_coefficients
    next(row for row in rows if row.basis_label == 'Y22+').value.free = True
    with pytest.raises((RuntimeError, ValueError), match=r'FullProf turns Y22\+ and its minus'):
        project.export('FullProf', tmp_path / 'out')
    assert not (tmp_path / 'out').exists()


def test_a_size_model_fullprof_does_not_have_is_refused(tmp_path):
    structure, sections = powder.anisotropic_sample('size')
    sections = sections.replace('size_model\n', 'size_model\n_microstructure.size_axial_form\n')
    sections = sections.replace('salt uniaxial', 'salt uniaxial spheroid')
    source = powder.write_project(
        tmp_path / 'source',
        structure=structure,
        experiment=powder.experiment_text('neutron', sections=sections),
    )
    surface.refusal(source, tmp_path / 'out', 'FullProf', 'FullProf has no uniaxial size model')


def _two_patterns(directory, *, structure=None, sections=('', '')):
    """The salt in two patterns, and a phase 'other' in the second one alone."""
    source = powder.write_project(
        directory,
        structure=structure,
        experiment=powder.experiment_text('neutron', sections=sections[0]),
    )
    (source / 'structures/other.edi').write_text(powder.phase_text('other'))
    (source / 'experiments/second.edi').write_text(
        powder.experiment_text(
            'neutron', 'second', links='salt 0.4\nother 0.2', sections=sections[1]
        )
    )
    return source


def _phase_lines(lines, name):
    """The lines of one phase: from its name to the next phase or to the end."""
    start = lines.index(name)
    ends = [i for i, line in enumerate(lines) if line.startswith('! Data for PHASE number')]
    return lines[start : min((i for i in ends if i > start), default=len(lines))]


def test_a_phase_lists_the_patterns_it_contributes_to(tmp_path):
    source = _two_patterns(tmp_path / 'source', sections=('', ORIENTATION))
    project = edi.Project.load(source)
    names = [experiment.name for experiment in project.experiments]
    lines = _exported(project, tmp_path / 'out')
    second = names.index('second') + 1
    for phase, patterns in (('salt', [1, 2]), ('other', [second])):
        block = _phase_lines(lines, phase)
        # Two atoms, no distances or angles, a structural phase (Jbt=0) without strain lines.
        assert _after(block, 'Nat Dis Ang Jbt Isy Str Furth ATZ Nvk More') == [['2'] + ['0'] * 9]
        flags = ['1' if number in patterns else '0' for number in (1, 2)]
        assert _after(block, 'Contributions (0/1)') == [flags]
        for number in (1, 2):
            # No reflection file, the TCH profile and the job of a neutron pattern.
            options = _after(block, f'Irf Npr Jtyp Nsp_Ref Ph_Shift for Pattern# {number}')
            assert options == ([['0', '7', '1', '0', '0']] if number in patterns else [])
            # The direction of the preferred orientation, 0 0 1 where there is none.
            textured = phase == 'salt' and number == second
            axis = ['1', '0', '0'] if textured else ['0', '0', '1']
            directions = _after(block, f'Pr1 Pr2 Pr3 Brind Rmua Rmub Rmuc for Pattern# {number}')
            assert directions == ([[*axis, '1', '0', '0', '0']] if number in patterns else [])
            profile = f'!-------> Profile Parameters for Pattern # {number} '
            assert sum(line.startswith(profile) for line in block) == (number in patterns)


def test_a_le_bail_phase_is_profile_matching_with_a_constant_scale(tmp_path):
    source = powder.write_project(
        tmp_path / 'source', structure=powder.phase_text(extras='_structure.calc_method le_bail')
    )
    lines = _exported(edi.Project.load(source), tmp_path / 'out')
    # Jbt=2 keeps the atoms of the structure.
    rows = _after(lines, 'Nat Dis Ang Jbt Isy Str Furth ATZ Nvk More')
    assert rows == [['2', '0', '0', '2'] + ['0'] * 6]


def test_strain_lines_belong_to_every_pattern_of_a_phase_or_to_none(tmp_path):
    structure, strain = powder.anisotropic_sample('strain')
    source = _two_patterns(tmp_path / 'both', structure=structure, sections=(strain, strain))
    lines = _exported(edi.Project.load(source), tmp_path / 'out')
    # Str=1 is the quartic strain; the phase without it keeps 0.
    for phase, flag in (('salt', '1'), ('other', '0')):
        (options,) = _after(_phase_lines(lines, phase), 'Nat Dis Ang Jbt Isy Str')
        assert options[5] == flag
    source = _two_patterns(tmp_path / 'one', structure=structure, sections=(strain, ''))
    message = 'salt: FullProf needs Stephens strain in every pattern of a phase, or in none'
    surface.refusal(source, tmp_path / 'refused', 'FullProf', message)


@pytest.mark.parametrize(
    ('fault', 'message'),
    [
        ('pawley', 'salt: FullProf has no Pawley mode'),
        ('unused', 'other: phase is unused'),
    ],
)
def test_a_phase_fullprof_cannot_take_is_refused(tmp_path, fault, message):
    extras = '_structure.calc_method pawley' if fault == 'pawley' else ''
    source = powder.write_project(tmp_path / 'source', structure=powder.phase_text(extras=extras))
    if fault == 'unused':
        (source / 'structures/other.edi').write_text(powder.phase_text('other'))
    surface.refusal(source, tmp_path / 'out', 'FullProf', message)
