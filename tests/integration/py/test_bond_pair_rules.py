"""Per-pair bond rules through Python and both command lines, against hand counts."""

from __future__ import annotations

import re
import subprocess
import sys

import edi
import pytest
import test_c13_t4_march as march

from tests.fixtures import calibration_transitions as proof

WINDOW = ((-1, 2), (-1, 2), (-1, 2))
# Ho2BaNiO5 (D1B tutorial): Ni-O 1.877 (x2) and 2.190 (x4) Å. The automatic Ni-O range is
# [0, 1.24 + 0.66 + 0.25] = [0, 2.15] Å, so Ni bonds to the two apical O only.
SITES = (
    ('BA', 'c', 'Ba', 0.5, 0.5, 0),
    ('HO', 'j', 'Ho', 0.5, 0, 0.20263),
    ('NI', 'a', 'Ni', 0, 0, 0),
    ('O1', 'l', 'O', 0, 0.2439, 0.1496),
    ('O2', 'b', 'O', 0, 0.5, 0.5),
)
PAIRS = {
    tuple(sorted(pair))
    for pair in [(a, b) for a in ('Ba', 'Ho', 'Ni', 'O') for b in ('Ba', 'Ho', 'Ni', 'O')]
}


def ho2banio5(path):
    march._project(path, None)
    source = path / 'structures/structure.edi'
    text = source.read_text().replace('"P m -3 m"', '"I m m m"')
    for key, value in zip('abc', (3.75413, 5.72995, 11.2693), strict=True):
        text = text.replace(f'_cell.length_{key} 2\n', f'_cell.length_{key} {value}\n')
    rows = '\n'.join(f'{n} {w} {e} Biso {x} {y} {z} 1 0.5' for n, w, e, x, y, z in SITES)
    assert 'X a Gd Biso 0 0 0 0.7 0.8' in text, 'The test input keeps the one-atom vehicle layout'
    source.write_text(text.replace('X a Gd Biso 0 0 0 0.7 0.8', rows))
    return source


def nickel(project):
    """The bonded distances of the Ni image nearest the window centre."""
    geometry = project.structure.geometry(view_range=WINDOW)
    atoms = geometry.expanded_atom_sites
    images = [
        (sum((p - 0.5) ** 2 for p in (x, y, z)), int(i))
        for i, site, x, y, z in zip(
            atoms.id, atoms.atom_site_id, atoms.fract_x, atoms.fract_y, atoms.fract_z, strict=True
        )
        if site == 'NI'
    ]
    own = min(images)[1]
    bonds = geometry.geom_bond
    return sorted(
        d
        for a, b, d in zip(
            bonds.expanded_atom_site_id_1,
            bonds.expanded_atom_site_id_2,
            bonds.distance,
            strict=True,
        )
        if own in {int(a), int(b)}
    )


def native(*args):
    return proof.cli('bonds', *map(str, args))


def python(*args):
    return subprocess.run(
        [sys.executable, '-m', 'edi', 'bonds', *map(str, args)],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )


COMMAND_LINES = {'native': native, 'python': python}


def listing(run, folder):
    result = run('list', folder, 'structure')
    assert result.returncode == 0, 'bonds list succeeds: ' + result.stderr
    lines = [line.split('\t') for line in result.stdout.strip().splitlines()]
    assert lines[0] == ['pair', 'min', 'max', 'bonded', 'rule'], 'bonds list prints its header'
    out = {}
    for cells in lines[1:]:
        pair = tuple(sorted(re.findall(r'[A-Z][a-z]?', cells[0])))
        out[pair] = (float(cells[1]), float(cells[2]), cells[3], cells[4])
    return out


def test_python_project_without_rows_bonds_automatically(tmp_path):
    ho2banio5(tmp_path / 'p')
    project = edi.Project.load(tmp_path / 'p')
    assert nickel(project) == pytest.approx([1.877] * 2, abs=2e-3), (
        'Without pair rows Ni bonds to the two apical O by the automatic rule'
    )
    project.save_as(tmp_path / 'saved')
    assert '_geom_bond_rule' not in (tmp_path / 'saved/structures/structure.edi').read_text(), (
        'A structure with no pair rows saves no _geom_bond_rule loop'
    )


def test_python_reads_and_saves_rows(tmp_path):
    source = ho2banio5(tmp_path / 'p')
    source.write_text(
        source.read_text()
        + '\nloop_\n_geom_bond_rule.element_1\n_geom_bond_rule.element_2\n'
        + '_geom_bond_rule.min_distance\n_geom_bond_rule.max_distance\n_geom_bond_rule.enabled\n'
        + 'O Ni 0 2.3 true\n'
    )
    project = edi.Project.load(tmp_path / 'p')
    assert nickel(project) == pytest.approx([1.877] * 2 + [2.190] * 4, abs=2e-3), (
        'A Ni-O row up to 2.3 Å bonds Ni to all six O in Python'
    )
    assert len(project.structure.geom.bond_rules) == 1, 'Python reaches the one pair row'
    project.save_as(tmp_path / 'saved')
    saved = (tmp_path / 'saved/structures/structure.edi').read_text()
    assert re.search(r'(?m)^Ni\s+O\s+0\S*\s+2\.30*\s+true\s*$', saved), (
        'The row saves as Ni O 0 2.3 true, its elements in text order'
    )
    assert nickel(edi.Project.load(tmp_path / 'saved')) == pytest.approx(
        [1.877] * 2 + [2.190] * 4, abs=2e-3
    ), 'The reopened row still bonds Ni to six O'


@pytest.mark.parametrize('line', sorted(COMMAND_LINES))
def test_command_line_set_off_reset_and_margin(tmp_path, line):
    run = COMMAND_LINES[line]
    folder = tmp_path / 'p'
    source = ho2banio5(folder)

    rows = listing(run, folder)
    assert set(rows) == PAIRS, (
        'bonds list shows one row per element pair, the same element twice included'
    )
    assert rows['Ni', 'O'] == (
        pytest.approx(0),
        pytest.approx(2.15, abs=1e-4),
        'yes',
        'automatic',
    ), 'The Ni-O pair lists its automatic range 0 to 1.24 + 0.66 + 0.25 Å'

    assert run('set', folder, 'structure', 'Ni', 'O', 0, 2.3).returncode == 0, 'bonds set succeeds'
    assert nickel(edi.Project.load(folder)) == pytest.approx(
        [1.877] * 2 + [2.190] * 4, abs=2e-3
    ), 'A Ni-O rule up to 2.3 Å set from the command line bonds Ni to six O'
    assert listing(run, folder)['Ni', 'O'][3] == 'set', 'bonds list marks the set pair'

    assert run('set', folder, 'structure', 'Ni', 'O', 0, 2.3, '--off').returncode == 0, (
        'bonds set --off succeeds'
    )
    assert nickel(edi.Project.load(folder)) == [], 'A Ni-O rule switched off bonds Ni to no O'
    assert listing(run, folder)['Ni', 'O'][2] == 'no', 'bonds list shows the pair off'

    before = source.read_bytes()
    refused = run('set', folder, 'structure', 'Ni', 'O', 2.3, 2.0)
    assert refused.returncode != 0, 'A minimum above the maximum is refused'
    assert source.read_bytes() == before, 'A refused rule leaves the structure file unchanged'

    assert run('reset', folder, 'structure', 'O', 'Ni').returncode == 0, 'bonds reset succeeds'
    assert '_geom_bond_rule' not in source.read_text(), 'Reset removes the last pair row'
    assert nickel(edi.Project.load(folder)) == pytest.approx([1.877] * 2, abs=2e-3), (
        'After reset Ni bonds by the automatic rule again'
    )

    assert run('margin', folder, 'structure', 0.3).returncode == 0, 'bonds margin succeeds'
    assert re.search(r'(?m)^_geom\.bond_distance_inc 0\.30*\s*$', source.read_text()), (
        'bonds margin writes the bond length margin'
    )
    assert nickel(edi.Project.load(folder)) == pytest.approx(
        [1.877] * 2 + [2.190] * 4, abs=2e-3
    ), 'A 0.3 Å margin lifts the automatic Ni-O limit to 2.20 Å, reaching the 2.190 Å O'
    assert listing(run, folder)['Ni', 'O'][1] == pytest.approx(2.2, abs=1e-4), (
        'bonds list shows the automatic Ni-O maximum with the new margin'
    )


def test_command_line_help_names_the_actions():
    for result in (native('--help'), python('--help')):
        assert result.returncode == 0, 'bonds --help succeeds'
        text = result.stdout + result.stderr
        assert all(word in text for word in ('list', 'set', 'reset', 'margin')), (
            'bonds help names list, set, reset and margin'
        )
