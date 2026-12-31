# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: S101 - pytest tests
"""The Python names of the parameter reference, read from a small stand-in for the module."""

from __future__ import annotations

import importlib.util
import json
import sys
import types
from collections import UserList
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().with_name('python-reference.py')
ITEMS = {
    'extinction': ['type', 'domain_radius'],
    'preferred_orientation': ['march_r'],
    'linked_structure': ['scale', 'weight_fraction'],
    'alias': ['id'],
    'refln': ['f_calc', 'wavelength'],
}
# Written by hand from the stand-in classes below.
EXPECTED = {
    'alias.id': ['project.analysis.aliases[0].id'],
    'extinction.domain_radius': ['project.experiments[0].extinction.domain_radius'],
    'extinction.type': ['project.experiments[0].extinction.type'],
    'linked_structure.scale': ['project.experiments[0].linked_structures[0].scale'],
    'linked_structure.weight_fraction': [
        'project.experiments[0].linked_structures[0].weight_fraction'
    ],
    'preferred_orientation.march_r': ['project.experiments[0].preferred_orientation[0].march_r'],
    'refln.f_calc': ['project.experiments[0].refln.f_calc'],
}


def stand_in() -> types.ModuleType:
    """The shapes the real module has: a renamed class, a computed column and rows of a loop."""
    module = types.ModuleType('edi')

    def kind(name: str, **fields: object) -> type:
        made = type(name, (), {'__module__': 'edi', **fields})
        setattr(module, name, made)
        return made

    def not_calculated(_self: object) -> None:
        raise ValueError('no data')

    # The census calls its owner ExtinctionBase, which the module does not have.
    extinction = kind('BeckerCoppensExtinction', type='bc', domain_radius=1.0)
    row = kind('LinkedStructure', scale=1.0, weight_fraction=property(lambda _self: 0.5))
    preferred = kind('PrefOrient', march_r=1.0)
    refln = kind('Refln', f_calc=property(not_calculated))
    base = kind('ExperimentBase')
    module.PdExperimentBase = type('PdExperimentBase', (base,), {'__module__': 'edi'})
    experiment = type(
        'Experiment',
        (module.PdExperimentBase,),
        {
            '__module__': 'edi',
            'extinction': extinction(),
            'linked_structures': Rows([row()]),
            'preferred_orientation': Rows([preferred()]),
            'refln': refln(),
        },
    )
    analysis = kind('Analysis', aliases=Rows([kind('Alias', id='a')()]))
    kind('Structure')
    kind('Parameter')
    project = kind('Project', analysis=analysis(), experiments=Rows([experiment()]))
    project.load = staticmethod(lambda _folder: project())
    module.__build_commit__ = 'built'
    return module


class Rows(UserList):
    """A collection of the module."""


Rows.__module__ = 'edi'


@pytest.fixture
def script(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> types.ModuleType:
    monkeypatch.setitem(sys.modules, 'edi', stand_in())
    spec = importlib.util.spec_from_file_location('python_reference', SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    (tmp_path / 'data').mkdir()
    (tmp_path / 'app/examples').mkdir(parents=True)
    census = {
        'categories': [
            {
                'name': '_extinction',
                'owner': 'ExtinctionBase',
                'columns': [{'member': 'ExtinctionBase::type', 'items': ['type']}],
            },
            {
                'name': '_linked_structure',
                'row': 'LinkedStructure',
                'columns': [{'member': 'LinkedStructure::scale', 'items': ['scale']}],
            },
        ],
        'members': [
            {'member': 'Project::experiments'},
            {'member': 'ExperimentBase::extinction'},
            {'member': 'ExperimentBase::linked_structures'},
        ],
    }
    (tmp_path / 'data/category-census.json').write_text(json.dumps(census))
    (tmp_path / 'app/examples/metadata.json').write_text(json.dumps({'examples': {'one': {}}}))
    loops = {'preferred_orientation', 'linked_structure', 'alias', 'refln'}
    dictionary = {
        'categories': [{'id': name, 'loop': name in loops} for name in ITEMS],
        'items': [
            {'uid': f'{category}.{name}', 'category': category, 'name': name}
            for category, names in ITEMS.items()
            for name in names
        ],
    }
    (tmp_path / 'dictionary.json').write_text(json.dumps(dictionary))
    monkeypatch.setattr(module, 'ROOT', tmp_path, raising=False)
    # Where the script finds its tree when it has no ROOT of its own.
    monkeypatch.setattr(module, '__file__', str(tmp_path / 'tools/docs/python-reference.py'))
    return module


def run(
    script: types.ModuleType, tmp_path: Path, monkeypatch: pytest.MonkeyPatch, *more: str
) -> None:
    arguments = ['--dictionary', tmp_path / 'dictionary.json', '--output', tmp_path / 'paths.json']
    monkeypatch.setattr(sys, 'argv', ['python-reference.py', *map(str, arguments), *more])
    script.main()


def test_every_name_the_module_has_gets_its_path(
    script: types.ModuleType, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    run(script, tmp_path, monkeypatch)
    assert json.loads((tmp_path / 'paths.json').read_text())['paths'] == EXPECTED


def test_check_refuses_a_stale_file_and_leaves_it(
    script: types.ModuleType, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    run(script, tmp_path, monkeypatch)
    file = tmp_path / 'paths.json'
    stored = json.loads(file.read_text())
    # Another build commit alone is not a difference.
    file.write_text(json.dumps(stored | {'edi_build_commit': 'older'}))
    run(script, tmp_path, monkeypatch, '--check')
    del stored['paths']['extinction.domain_radius']
    stale = json.dumps(stored)
    file.write_text(stale)
    with pytest.raises(SystemExit, match=r'extinction\.domain_radius'):
        run(script, tmp_path, monkeypatch, '--check')
    assert file.read_text() == stale
