"""Run the crystallite freedom matrix through the production Qt experiment model."""

import json
import os
import subprocess
from pathlib import Path

import pytest
from defusedxml import ElementTree

from tests.fixtures.shape_freedom.cif_readback import assert_written_model, microstructure_loops
from tests.fixtures.shape_freedom.generate import (
    CELLS,
    SHAPES,
    TERMS,
    WRITE_CASES,
    fields,
    materialize,
)
from tests.integration.app.test_e04_t1_projects import runner

QML = Path(__file__).with_name('tst_crystallite_shape_freedom.qml')
SWITCH = 'CrystalliteShapeFreedom::test_switch'
SPARSE_SAVE = 'CrystalliteShapeFreedom::test_sparse_save'
SHAPE_CASES = [(setting, shape) for setting in CELLS for shape in SHAPES]
SYSTEM_LIMIT = 5.0


@pytest.fixture(scope='module')
def shape_app_run(tmp_path_factory, request):
    root = tmp_path_factory.mktemp('shape-app')
    selected = {item.callspec.id for item in request.session.items if item.path == Path(__file__)}
    switches = []
    for setting, shape in SHAPE_CASES:
        tag = f'{setting}-{shape}'
        if tag in selected:
            switches.append({'tag': tag, 'shape': shape, 'allowed': fields(setting, shape)})
            materialize(root / tag / 'starting-project', f'{setting}--ellipsoid--switch')
    sparse = [{'tag': case_id} for case_id in WRITE_CASES if case_id in selected]
    for case in sparse:
        materialize(root / case['tag'] / 'starting-project', case['tag'])
    (root / 'cases.json').write_text(
        json.dumps({'switches': switches, 'sparse': sparse, 'terms': sorted(TERMS)}),
        encoding='ascii',
    )
    report = root / 'qt.xml'
    functions = [name for name, cases in ((SWITCH, switches), (SPARSE_SAVE, sparse)) if cases]
    result = subprocess.run(
        [str(runner()), '-input', str(QML), *functions, '-o', f'{report},junitxml'],
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(root),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'XDG_CACHE_HOME': str(root / 'cache'),
            'XDG_CONFIG_HOME': str(root / 'config'),
        },
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        # One process startup and all independent case budgets. The XML still
        # checks each native case against its own unchanged system budget.
        timeout=30 + SYSTEM_LIMIT * (len(switches) + len(sparse)),
        check=False,
    )
    (root / 'qt.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    assert report.is_file(), 'The shared host must publish native case results.'
    suite = ElementTree.parse(report).getroot()
    has_failures = int(suite.attrib['failures']) + int(suite.attrib['errors']) > 0
    assert result.returncode >= 0 and (result.returncode != 0) == has_failures, (
        'The Qt host exit must agree with the reported case outcomes.'
    )
    for stage in ('initTestCase', 'cleanupTestCase'):
        case = suite.find(f"testcase[@name='CrystalliteShapeFreedom::{stage}']")
        assert case is not None and case.find('failure') is None, (
            f'The shared app host must complete {stage}.'
        )
    return root, suite


def _case_result(shape_app_run, function, tag):
    root, suite = shape_app_run
    name = f'{function}({tag})'
    report = suite.find(f"testcase[@name='{name}']")
    assert report is not None, f'The app must execute its independently named case {name}.'
    assert all(report.find(status) is None for status in ('failure', 'error', 'skipped')), (
        'The production app must complete the requested microstructure workflow: '
        + str([child.attrib for child in report if child.tag != 'system-out'])
    )
    assert float(report.attrib['time']) <= SYSTEM_LIMIT, (
        f'Each native microstructure case must complete within {SYSTEM_LIMIT} s: {name}.'
    )
    return root / tag


@pytest.mark.parametrize(('setting', 'shape'), SHAPE_CASES)
def test_app_shape_edit_uses_only_independent_fixed_fields(shape_app_run, setting, shape):
    case_root = _case_result(shape_app_run, SWITCH, f'{setting}-{shape}')
    allowed = fields(setting, shape)
    if allowed:
        tables = microstructure_loops(case_root / 'saved-project')
        assert tables.keys() == {'microstructure', 'microstructure_shape'}, (
            'App save writes the selected models and shape under their new category names.'
        )
        assert len(tables['microstructure']) == 1 and tables['microstructure'][0].keys() == {
            'structure_id',
            'size_model',
            'strain_model',
            'broad_gauss_strain',
            'broad_lorentz_strain',
        }, 'Only the current isotropic strain provides width columns after the app shape switch.'
        columns = {'structure_id', 'shape', *allowed}
        if setting == 'orthorhombic' and shape == 'cylinder':
            columns.add('shape_axis')
        assert (
            len(tables['microstructure_shape']) == 1
            and tables['microstructure_shape'][0].keys() == columns
        ), 'App save writes only the geometry used by this shape and Laue setting.'


@pytest.mark.parametrize('case_id', WRITE_CASES)
def test_app_microstructure_writes_only_chosen_models(shape_app_run, case_id):
    case_root = _case_result(shape_app_run, SPARSE_SAVE, case_id)
    for saved in ('saved-project', 'reopened-project'):
        assert_written_model(case_root / saved, WRITE_CASES[case_id])
