# SPDX-License-Identifier: BSD-3-Clause
"""A FullProf phase described by symmetry modes (Jbt=-6, Isy=2) opens with its mode families.

The case is FullProf's Ho2BaCuO5 example on WISH. The values come from outside edi: the control
file's own amplitudes, vectors and codes, and `magnetic.edi`, built from the moments and unitary
vectors FullProf prints (see the fixture's README). A displaced coordinate follows FullProf's rule
for its mode format, the reference position plus each amplitude times Coeff times its vector.

Only the magnetic phase is kept, with its TOF extinction and special reflections removed: those
are read elsewhere, and this test is about the modes.
"""

import re
import shutil
from pathlib import Path

import edi
import pytest

_WISH = Path(__file__).resolve().parent / 'fixtures' / 'symmetry_mode_fitting' / 'wish'
_SOURCE = _WISH / 'source' / 'Ho2BaCuO5_1p5K_modes.pcr'
_LMO = _WISH.parent / 'lmo'


def _one_phase(control: Path, destination: Path) -> Path:
    for companion in (_WISH / 'source').iterdir():
        if companion.suffix != '.pcr':
            shutil.copyfile(companion, destination / companion.name)
    lines = control.read_text(encoding='utf-8').splitlines()
    second = next(i for i, line in enumerate(lines) if 'PHASE number:   2' in line)
    limits = next(i for i, line in enumerate(lines) if line.startswith('!  2Th1/TOF1'))
    lines = lines[:second] + lines[limits:]
    phases = next(i for i, line in enumerate(lines) if line.startswith('!Nph')) + 1
    lines[phases] = ' '.join(['1', *lines[phases].split()[1:]])
    kept = []
    skip = 0
    for i, raw in enumerate(lines):
        line = raw
        if skip:
            skip -= 1
            continue
        if line.startswith('! Special reflections'):
            skip = 3  # the column header and the two reflections
            continue
        above = lines[i - 1] if i else ''
        if above.startswith('!Irf Npr Jtyp'):
            line = ' '.join(field if n != 3 else '0' for n, field in enumerate(line.split()))
        elif above.startswith('!  Scale          Extinc') or (
            i > 1 and lines[i - 2].startswith('!  Scale          Extinc')
        ):
            line = ' '.join(field if n != 1 else '0' for n, field in enumerate(line.split()))
        kept.append(line)
    text = '\n'.join(kept) + '\n'
    # The frozen copy writes the varied-parameter count without the comment the reader keys on.
    marker = next(
        line[line.index('!Number of') :]
        for line in _SOURCE.read_text(encoding='utf-8').splitlines()
        if '!Number of' in line
    )
    text = re.sub(r'(?m)^0 !Number of varied parameters$', '0 ' + marker, text)
    target = destination / 'wish.pcr'
    target.write_text(text, encoding='utf-8')
    return target


def _section(text: str, key: str) -> list[list[str]]:
    lines = text.splitlines()
    start = next(i for i, line in enumerate(lines) if line.split()[:1] == [key])
    count = int(lines[start].split()[1])
    rows = [
        line.split() for line in lines[start + 1 :] if line.strip() and not line.startswith('!')
    ]
    rows = [row for row in rows if row[0].lower() != 'max_amplitude']
    return rows[:count]


def _amplitudes(project) -> tuple[list, list]:
    rows = [parameter for parameter in project.parameters if parameter.name == 'value']
    displacive = [row for row in rows if 'displacive' in row.description]
    magnetic = [row for row in rows if 'displacive' not in row.description]
    return magnetic, displacive


@pytest.fixture(scope='module')
def fitted(tmp_path_factory):
    return edi.Project.load(
        str(_one_phase(_WISH / 'fixed' / 'input.pcr', tmp_path_factory.mktemp('fixed')))
    )


def test_magnetic_modes_give_fullprofs_moments_and_amplitudes(fitted):
    reference = (_WISH / 'magnetic.edi').read_text(encoding='utf-8')
    structure = fitted.structures['Ho2BaCuO5']
    moments = {row.id: row for row in structure.atom_site_moment}
    expected = re.findall(r'(?m)^(Ho\d_\d|Cu_\d) (\S+) (\S+) (\S+)$', reference)
    assert sorted(moments) == sorted(label for label, *_ in expected), (
        'every FullProf moment site has one moment row'
    )
    for label, *components in expected:
        row = moments[label]
        got = (row.crystalaxis_x.value, row.crystalaxis_y.value, row.crystalaxis_z.value)
        assert got == pytest.approx([float(value) for value in components], abs=1e-9), (
            f'moment of {label} equals the reference'
        )
    values = re.findall(r'(?m)^\d+ Pnma\[\S+\]\S+ (\S+)$', reference)
    magnetic, _ = _amplitudes(fitted)
    assert [row.value for row in magnetic] == pytest.approx(
        [float(value) for value in values], rel=1e-12
    ), 'magnetic amplitudes equal the reference'


def test_displacive_modes_move_the_reference_positions(fitted):
    text = (_WISH / 'fixed' / 'input.pcr').read_text(encoding='utf-8')
    amplitudes = [float(row[1]) for row in _section(text, 'A_MODES')]
    shifts: dict[str, list[float]] = {}
    for number, atom, _irrep, *vector, coeff in _section(text, 'V_MODES'):
        shift = shifts.setdefault(atom, [0.0, 0.0, 0.0])
        for axis in range(3):
            shift[axis] += amplitudes[int(number) - 1] * float(coeff) * float(vector[axis])
    reference = {
        fields[0]: [float(value) for value in fields[4:7]]
        for fields in (line.split() for line in text.split('V_MODES', 1)[0].splitlines())
        if len(fields) == 11 and re.fullmatch(r'[A-Z][a-z]?\d?_\d', fields[0])
    }
    sites = {site.id: site for site in fitted.structures['Ho2BaCuO5'].atom_sites}
    assert sorted(sites) == sorted(reference), 'every FullProf atom has one site'
    for label, start in reference.items():
        shift = shifts.get(label, [0.0, 0.0, 0.0])
        site = sites[label]
        got = (site.fract_x.value, site.fract_y.value, site.fract_z.value)
        assert got == pytest.approx([start[axis] + shift[axis] for axis in range(3)], abs=1e-12), (
            f'position of {label} is the reference plus its mode shifts'
        )
    _, displacive = _amplitudes(fitted)
    assert len(displacive) == len(amplitudes), 'one displacive amplitude per FullProf mode'
    # ISODISTORT's normalisation keeps FullProf's signs and zeros.
    for row, amplitude in zip(displacive, amplitudes, strict=True):
        assert (row.value > 0) == (amplitude > 0) and (row.value == 0) == (amplitude == 0), (
            "displacive amplitudes keep FullProf's signs and zeros"
        )


def test_refinement_codes_free_exactly_the_coded_amplitudes(tmp_path):
    project = edi.Project.load(str(_one_phase(_SOURCE, tmp_path)))
    text = _SOURCE.read_text(encoding='utf-8')
    magnetic, displacive = _amplitudes(project)
    for rows, key in ((magnetic, 'MA_MODES'), (displacive, 'A_MODES')):
        coded = [float(row[2]) != 0 for row in _section(text, key)]
        assert [row.free for row in rows] == coded, (
            f'{key} codes free exactly the coded amplitudes'
        )


def test_magnetic_mode_labels_name_their_point_irrep_and_orbit(tmp_path):
    source = tmp_path / 'source'
    source.mkdir()
    project = edi.Project.load(str(_one_phase(_WISH / 'fixed' / 'input.pcr', source)))
    project.save_as(str(tmp_path / 'saved'))
    saved = '\n'.join(
        path.read_text(encoding='utf-8')
        for path in sorted((tmp_path / 'saved' / 'structures').glob('*.edi'))
    )
    label = re.compile(r'Pnma\[[\d,/]+\]m\S+?\]m\d+\(a\)')
    expected = label.findall((_WISH / 'magnetic.edi').read_text(encoding='utf-8'))
    assert len(expected) == 18, 'the reference labels every magnetic mode'
    assert label.findall(saved) == expected, (
        'each label names the k point, irrep, orbit and number of its FullProf mode'
    )


def _changed_lmo(destination: Path, old: str, new: str) -> str:
    text = (_LMO / 'fixed.pcr').read_text(encoding='utf-8')
    assert text.count(old) == 1, 'the changed mode vector is listed once'
    shutil.copyfile(_LMO / 'lamn_3t2.dat', destination / 'lamn_3t2.dat')
    control = destination / 'LMO_Modes_Pnma.pcr'
    control.write_text(text.replace(old, new), encoding='utf-8')
    return str(control)


def test_a_mode_vector_of_an_unlisted_atom_is_refused(tmp_path):
    # The atom list has La, Mn, O1 and O2.
    control = _changed_lmo(
        tmp_path,
        '1  O1      R4+             0.000000  0.031721',
        '1  O9      R4+             0.000000  0.031721',
    )
    with pytest.raises(edi.IoError, match='unknown atom O9'):
        edi.Project.load(control)


def test_a_mode_without_displacement_is_refused(tmp_path):
    # The second mode has this one vector, so at zero it displaces no atom.
    control = _changed_lmo(
        tmp_path,
        '2  La      R5+             0.000000  0.000000 -0.089721',
        '2  La      R5+             0.000000  0.000000  0.000000',
    )
    with pytest.raises(edi.IoError, match=r'Q2_R5\+ moves nothing'):
        edi.Project.load(control)
