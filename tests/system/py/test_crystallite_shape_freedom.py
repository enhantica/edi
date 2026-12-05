"""Check which crystallite dimensions and orientations each Laue setting can fit."""

import math
import re
import subprocess

import edi
import gemmi
import pytest

from tests.fixtures.shape_freedom.cif_readback import microstructure_loops
from tests.fixtures.shape_freedom.generate import (
    CELLS,
    SHAPES,
    TERMS,
    WRITE_CASES,
    fields,
    materialize,
)
from tests.system.py.test_powder_calculation_cli import cli

CASES = [(setting, shape) for setting in CELLS for shape in SHAPES]


def _shape(project):
    return project.experiments[0].microstructure['phase']


def _free_names(row):
    return {name for name in TERMS if getattr(row, name).free}


@pytest.mark.parametrize(('setting', 'shape'), CASES)
def test_shape_freedom_python_and_round_trip(tmp_path, setting, shape):
    allowed = set(fields(setting, shape))
    if not allowed:
        initial = materialize(tmp_path / 'initial', f'{setting}--ellipsoid--fixed')
        project = edi.Project.load(initial)
        with pytest.raises(ValueError, match=r'cylinder.*cubic'):
            _shape(project).shape = shape
        assert _shape(project).shape == 'ellipsoid', (
            'A refused cubic cylinder keeps its prior shape.'
        )
        return

    initial = materialize(tmp_path / 'initial', f'{setting}--{shape}--fixed')
    project = edi.Project.load(initial)
    row = _shape(project)
    for name in sorted(allowed):
        getattr(row, name).free = True
    leaks = []
    for name in sorted(TERMS - allowed):
        try:
            getattr(row, name).free = True
        except ValueError:
            continue
        if getattr(row, name).free:
            leaks.append(name)
            getattr(row, name).free = False
    assert _free_names(row) == allowed, (
        'The explicitly requested independent shape parameters become free in Python.'
    )
    active = {parameter.name for parameter in project.free_parameters} & TERMS
    assert active == allowed, 'Every independent shape flag reaches the Python fit parameter list.'
    saved = tmp_path / 'saved'
    project.save_as(saved)
    reopened = edi.Project.load(saved)
    assert _free_names(_shape(reopened)) == allowed, (
        'Saving and opening a shape preserves exactly its independent free dimensions and angles.'
    )
    assert not leaks, 'Python must refuse or keep fixed every redundant shape term: ' + repr(leaks)


def _unrelated(project):
    return [
        (parameter.name, parameter.free)
        for parameter in project.parameters
        if parameter.name not in TERMS | {'broad_gauss_size', 'broad_lorentz_size'}
    ]


@pytest.mark.parametrize('setting', CELLS)
def test_size_model_switch_starts_shape_parameters_fixed(tmp_path, setting):
    initial = materialize(tmp_path / 'initial', f'{setting}--ellipsoid--switch')
    project = edi.Project.load(initial)
    row = _shape(project)
    before = _unrelated(project)
    assert row.broad_lorentz_size.free and {free for _, free in before} == {True, False}, (
        'The switch input has an active size flag and both free and fixed unrelated parameters.'
    )
    row.size_model = 'shape'
    assert row.size_model == 'shape', (
        'The public Python setter selects the crystallite shape model.'
    )
    assert _unrelated(project) == before, (
        'Changing the size model preserves every unrelated fit flag, including strain.'
    )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    reopened = edi.Project.load(saved)
    assert (_free_names(row), _free_names(_shape(reopened))) == (set(), set()), (
        'New shape parameters start fixed even when the previous isotropic size was free.'
    )
    assert _unrelated(reopened) == before, 'Save and reopen retain every unrelated fit flag.'


def _fit(binary, root, target):
    return subprocess.run(
        [
            str(binary),
            'fit',
            str(root),
            '--output',
            str(target),
            '--report',
            'machine',
            '--cores',
            '1',
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=10,
    )


@pytest.mark.parametrize(('setting', 'shape'), CASES)
def test_cli_shape_fit_uses_only_independent_columns(tmp_path, setting, shape):
    allowed = set(fields(setting, shape))
    binary = cli()
    stage = 'fit' if allowed else 'unavailable'
    case_id = f'{setting}--{shape}--{stage}'
    source = materialize(tmp_path / case_id, case_id)
    saved = tmp_path / 'fit-output'
    result = _fit(binary, source, saved)
    log = result.stdout + result.stderr
    if not allowed:
        assert result.returncode != 0 and re.search(r'cylinder.*cubic', log, re.IGNORECASE), (
            'The CLI must name cubic symmetry when it refuses a cylinder: ' + log
        )
        return

    assert result.returncode == 0 and f'n_free={len(allowed)}\n' in result.stdout, (
        'The CLI solver must count exactly the independent shape parameters: ' + log
    )
    assert _free_names(_shape(edi.Project.load(saved))) == allowed, (
        'The CLI-saved project can reopen with exactly the original independent free parameters.'
    )


FORBIDDEN = [
    (setting, shape, term)
    for setting, shape in CASES
    if fields(setting, shape)
    for term in sorted(TERMS.difference(fields(setting, shape)))
]


@pytest.mark.parametrize(('setting', 'shape', 'term'), FORBIDDEN)
def test_cli_rejects_or_fixes_redundant_shape_flags(tmp_path, setting, shape, term):
    allowed = set(fields(setting, shape))
    case_id = f'{setting}--{shape}--{term}'
    source = materialize(tmp_path / case_id, case_id)
    saved = tmp_path / 'fit-output'
    result = _fit(cli(), source, saved)
    log = (result.stdout + result.stderr).replace(str(source), '<project>')
    if result.returncode:
        assert term in log and 'undeterminable' not in log.lower(), (
            'The CLI must name the redundant field on admission before a solver diagnostic: ' + log
        )
        return

    assert f'n_free={len(allowed)}\n' in result.stdout, (
        'An admitted redundant flag must leave the number of independent columns unchanged: ' + log
    )
    assert _free_names(_shape(edi.Project.load(saved))) == allowed, (
        'A saved project must contain only the independent free flags after admission.'
    )


def _cell(token):
    number = gemmi.cif.as_number(token)
    return (
        number
        if math.isfinite(number)
        else (token if token in {'.', '?'} else gemmi.cif.as_string(token))
    )


def _active_rows(rows):
    return {
        (row['structure_id'], row.get('label')): {key: _cell(token) for key, token in row.items()}
        for row in rows
    }


def _assert_written_model(directory, expected):
    actual = microstructure_loops(directory)
    assert actual.keys() == expected.keys(), (
        'Save emits only the applicable microstructure loops under their new names.'
    )
    for category, rows in expected.items():
        columns = set().union(*(row.keys() for row in rows))
        assert len(actual[category]) == len(rows) and all(
            row.keys() == columns for row in actual[category]
        ), 'Only model-owned rows and the union of their used columns are written.'
        filled = [{column: row.get(column, '.') for column in columns} for row in rows]
        assert _active_rows(actual[category]) == _active_rows(filled), (
            'Values follow their phase and basis label, and inapplicable cells are exactly dots.'
        )


@pytest.mark.parametrize('case_id', WRITE_CASES)
@pytest.mark.parametrize('surface', ['python', 'cli'])
def test_microstructure_writes_only_chosen_models(tmp_path, case_id, surface):
    source = materialize(tmp_path / case_id, case_id)
    saved = tmp_path / 'saved'
    expected = WRITE_CASES[case_id]
    if surface == 'cli':
        result = _fit(cli(), source, saved)
        assert result.returncode == 0, (
            'CLI must read the new loops and publish its fit: ' + result.stderr
        )
    else:
        project = edi.Project.load(source)
        project.save_as(saved)
    _assert_written_model(saved, expected)
    reopened = edi.Project.load(saved)
    second_save = tmp_path / 'reopened'
    reopened.save_as(second_save)
    _assert_written_model(second_save, expected)
