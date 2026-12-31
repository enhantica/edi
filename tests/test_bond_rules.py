# SPDX-License-Identifier: BSD-3-Clause
"""Bond rules per element pair through a project save and both command lines."""

import shutil
import subprocess
import sys
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest

HO2BANIO5 = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_ho2banio5-d1b/project'
STRUCTURE = 'Ho2BaNiO5_14_80'
# The automatic Ni-O maximum, r(Ni) + r(O) + 0.25 Å from the covalent radii of Cordero et al.,
# Dalton Trans. 2008, 2832 (Ni 1.24, O 0.66), as tests/fixtures/polyhedra_defaults/README.md
# counts it by hand.
NI_O_AUTOMATIC_MAX = 1.24 + 0.66 + 0.25


def _native_cli():
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return cli if cli.is_file() else cli.with_suffix('.exe')


def _commands():
    return {
        'python': [sys.executable, '-m', 'edi'],
        'native': [str(_native_cli())],
    }


def _run(command, *args):
    result = subprocess.run(
        [*command, 'bonds', *map(str, args)],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert result.returncode == 0, result.stderr
    return result.stdout


def _listed(output):
    rows = {}
    for line in output.splitlines()[1:]:
        pair, low, high, bonded, rule = line.split('\t')
        rows[pair] = (float(low), float(high), bonded, rule)
    return rows


def test_bond_rules_survive_save_and_load(tmp_path):
    folder = shutil.copytree(HO2BANIO5, tmp_path / 'project')
    project = edi.Project.load(folder)
    geom = project.structures[STRUCTURE].geom
    assert dict(geom.bond_rules) == {}
    geom.bond_rules = {('Ni', 'O'): (1.8, 2.3, True), ('O', 'Ba'): (0.0, 0.0, False)}
    project.save()

    reloaded = edi.Project.load(folder).structures[STRUCTURE].geom
    assert dict(reloaded.bond_rules) == {
        ('Ni', 'O'): (1.8, 2.3, True),
        ('Ba', 'O'): (0.0, 0.0, False),
    }


@pytest.mark.parametrize('rule', [(2.3, 1.8, True), (-1.0, 2.0, True), (1.0, float('inf'), True)])
def test_a_refused_bond_rule_leaves_the_rules_unchanged(tmp_path, rule):
    project = edi.Project.load(shutil.copytree(HO2BANIO5, tmp_path / 'project'))
    geom = project.structures[STRUCTURE].geom
    with pytest.raises(ValueError, match='bond_rules'):
        geom.bond_rules = {('Ni', 'O'): rule}
    assert dict(geom.bond_rules) == {}


@pytest.mark.parametrize('kind', ['python', 'native'])
def test_bonds_command_sets_resets_and_lists_pairs(tmp_path, kind):
    command = _commands()[kind]
    folder = shutil.copytree(HO2BANIO5, tmp_path / 'project')

    rows = _listed(_run(command, 'list', folder, STRUCTURE))
    assert set(rows) == {
        'Ba-Ba',
        'Ba-Ho',
        'Ba-Ni',
        'Ba-O',
        'Ho-Ho',
        'Ho-Ni',
        'Ho-O',
        'Ni-Ni',
        'Ni-O',
        'O-O',
    }
    assert rows['Ni-O'][1] == pytest.approx(NI_O_AUTOMATIC_MAX, abs=0.005)
    assert rows['Ni-O'][2:] == ('yes', 'automatic')

    _run(command, 'set', folder, STRUCTURE, 'O', 'Ni', 1.8, 2.3)
    _run(command, 'set', folder, STRUCTURE, 'Ba', 'O', 0, 0, '--off')
    rows = _listed(_run(command, 'list', folder, STRUCTURE))
    assert rows['Ni-O'] == (1.8, 2.3, 'yes', 'set')
    assert rows['Ba-O'][2:] == ('no', 'set')
    saved = edi.Project.load(folder).structures[STRUCTURE].geom.bond_rules
    assert dict(saved) == {('Ni', 'O'): (1.8, 2.3, True), ('Ba', 'O'): (0.0, 0.0, False)}

    _run(command, 'reset', folder, STRUCTURE, 'Ni', 'O')
    _run(command, 'margin', folder, STRUCTURE, 0.3)
    rows = _listed(_run(command, 'list', folder, STRUCTURE))
    assert rows['Ni-O'][1] == pytest.approx(NI_O_AUTOMATIC_MAX + 0.05, abs=0.005)
    assert rows['Ni-O'][2:] == ('yes', 'automatic')
    assert set(dict(edi.Project.load(folder).structures[STRUCTURE].geom.bond_rules)) == {
        ('Ba', 'O')
    }


@pytest.mark.parametrize('kind', ['python', 'native'])
def test_bonds_command_refuses_a_bad_range(tmp_path, kind):
    command = _commands()[kind]
    folder = shutil.copytree(HO2BANIO5, tmp_path / 'project')
    result = subprocess.run(
        [*command, 'bonds', 'set', str(folder), STRUCTURE, 'Ni', 'O', '2.3', '1.8'],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert result.returncode == 1
    assert 'max_distance' in result.stderr
    assert dict(edi.Project.load(folder).structures[STRUCTURE].geom.bond_rules) == {}
