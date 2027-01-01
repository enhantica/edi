"""Run the crystallite freedom matrix through the production Qt experiment model."""

import gzip
import json
import os
import subprocess
from pathlib import Path

import pytest
from defusedxml import ElementTree

from tests.fixtures.model_switch import generate as model_switch
from tests.fixtures.shape_freedom.cif_readback import assert_written_model, microstructure_loops
from tests.fixtures.shape_freedom.generate import (
    CELLS,
    SHAPES,
    TERMS,
    WRITE_CASES,
    WRITTEN_MODELS,
    fields,
    materialize,
)
from tests.integration.app.test_e04_t1_projects import runner

QML = Path(__file__).with_name('tst_crystallite_shape_freedom.qml')
SWITCH = 'CrystalliteShapeFreedom::test_switch'
SPARSE_SAVE = 'CrystalliteShapeFreedom::test_sparse_save'
NEUTRAL = 'CrystalliteShapeFreedom::test_neutral_model_switch'
REFUSAL = 'CrystalliteShapeFreedom::test_unavailable_pattern'
CATALOGUE = 'CrystalliteShapeFreedom::test_model_catalogues'
REMOVED_FORM = 'CrystalliteShapeFreedom::test_removed_ellipsoidal_form'
UNIAXIAL_FORMS = 'CrystalliteShapeFreedom::test_uniaxial_forms'
AXIS_COLUMN = 'CrystalliteShapeFreedom::test_shape_axis_column'
IMPORTED_FORM = 'CrystalliteShapeFreedom::test_imported_form_label'
AXIS_ADMISSION = 'CrystalliteShapeFreedom::test_uniaxial_axis_admission'
AXIS_INPUTS = {
    'axis-zero': (('0', '0', '0'), False),
    'axis-oversized': (('1001', '0', '1'), False),
    'axis-fractional': (('0.5', '0', '1'), False),
    'axis-broken-orbit': (('1', '1', '1'), False),
    'axis-valid-nonprincipal': (('1', '0', '1'), True),
}
IMPORTED_FORMS = {
    'uniaxial': 'cw-uniaxial-isotropic-0.5',
    'ellipsoid': 'cw-ellipsoidal-isotropic-0.5',
    'fullprof': 'quadratic_cross',
}
SHAPE_CASES = [(setting, shape) for setting in CELLS for shape in SHAPES]
SYSTEM_LIMIT = 5.0


def _model_switch_inputs(root, selected):
    neutral = []
    refusals = []
    model_cases = set(model_switch.CASES + model_switch.SEEDED + model_switch.INVALID)
    for tag in sorted(selected & model_cases):
        _, _, phases, family, model = model_switch.choices(tag)
        witness = {
            'tag': tag,
            'phases': phases,
            'family': family,
            'model': model,
            'cubicUniaxial': model_switch.cubic_uniaxial(tag),
        }
        if tag in model_switch.INVALID:
            refusals.append(witness)
            stage = 'valid-shape'
        else:
            neutral.append(witness)
            stage = 'seeded' if tag in model_switch.SEEDED else 'working'
        model_switch.materialize(root / tag / 'starting-project', tag, stage)
    return neutral, refusals


def _imported_forms(root, selected):
    fixtures = Path(__file__).resolve().parents[2] / 'fixtures' / 'sample_broadening'
    inputs = []
    for model, source in IMPORTED_FORMS.items():
        tag = f'import-{model}'
        if tag not in selected:
            continue
        target = root / tag
        target.mkdir()
        if model == 'fullprof':
            observed = (
                fixtures.parents[2]
                / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic/pbso4.dat'
            )
            (target / 'pbso4.dat').write_bytes(observed.read_bytes())
            source_name = f'{source}.pcr'
            (target / source_name).write_bytes(
                (fixtures / 'fullprof' / source / source_name).read_bytes()
            )
        else:
            source_name = f'{source}.gpx'
            compressed = fixtures / 'gsas' / f'{source_name}.gz'
            (target / source_name).write_bytes(gzip.decompress(compressed.read_bytes()))
        inputs.append({'tag': tag, 'source': source_name, 'model': model})
    return inputs


def _axis_inputs(root, selected):
    inputs = []
    for tag, (axis, valid) in AXIS_INPUTS.items():
        if tag in selected:
            model_switch.materialize(
                root / tag / 'starting-project', 'cw--monoclinic-b--2--size--catalogue'
            )
            inputs.append({'tag': tag, 'axis': axis, 'valid': valid, 'phases': 2})
    return inputs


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
    neutral, refusals = _model_switch_inputs(root, selected)
    catalogue = [{'tag': tag, 'phases': 2} for tag in model_switch.CATALOGUES if tag in selected]
    for case in catalogue:
        model_switch.materialize(root / case['tag'] / 'starting-project', case['tag'])
    imports = _imported_forms(root, selected)
    axes = _axis_inputs(root, selected)
    (root / 'cases.json').write_text(
        json.dumps({
            'switches': switches,
            'sparse': sparse,
            'terms': sorted(TERMS),
            'neutral': neutral,
            'refusals': refusals,
            'catalogue': catalogue,
            'sizeOptions': model_switch.SIZE_OPTIONS,
            'strainOptions': model_switch.STRAIN_OPTIONS,
            'importedForms': imports,
            'axes': axes,
        }),
        encoding='ascii',
    )
    report = root / 'qt.xml'
    groups = (
        (SWITCH, switches),
        (SPARSE_SAVE, sparse),
        (NEUTRAL, neutral),
        (REFUSAL, refusals),
        (CATALOGUE, catalogue),
        (REMOVED_FORM, catalogue),
        (UNIAXIAL_FORMS, catalogue),
        (AXIS_COLUMN, catalogue),
        (IMPORTED_FORM, imports),
        (AXIS_ADMISSION, axes),
    )
    result = subprocess.run(
        [
            str(runner()),
            '-input',
            str(QML),
            *(name for name, cases in groups if cases),
            '-o',
            f'{report},junitxml',
        ],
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
        timeout=30 + SYSTEM_LIMIT * sum(len(cases) for _, cases in groups),
        check=False,
    )
    (root / 'qt.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    assert report.is_file(), 'The shared host must publish native case results.'
    suite = ElementTree.parse(report).getroot()
    assert result.returncode >= 0 and (result.returncode != 0) == any(
        int(suite.attrib[key]) for key in ('failures', 'errors')
    ), 'The Qt host exit must agree with the reported case outcomes.'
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
            'strain_gauss',
            'strain_lorentz',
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
        assert_written_model(case_root / saved, WRITTEN_MODELS[case_id])


@pytest.mark.parametrize('case_id', model_switch.CASES + model_switch.SEEDED)
def test_app_model_switch_preserves_calculated_pattern(shape_app_run, case_id):
    _case_result(shape_app_run, NEUTRAL, case_id)


@pytest.mark.parametrize('case_id', model_switch.INVALID)
def test_app_explains_unavailable_calculation(shape_app_run, case_id):
    _case_result(shape_app_run, REFUSAL, case_id)


@pytest.mark.parametrize('case_id', model_switch.CATALOGUES)
def test_app_model_selectors_offer_none_then_their_models(shape_app_run, case_id):
    _case_result(shape_app_run, CATALOGUE, case_id)


@pytest.mark.parametrize('case_id', model_switch.CATALOGUES)
def test_app_ellipsoid_has_no_form_selector(shape_app_run, case_id):
    _case_result(shape_app_run, REMOVED_FORM, case_id)


@pytest.mark.parametrize('case_id', model_switch.CATALOGUES)
def test_app_uniaxial_offers_all_three_physical_forms(shape_app_run, case_id):
    _case_result(shape_app_run, UNIAXIAL_FORMS, case_id)


@pytest.mark.parametrize('case_id', model_switch.CATALOGUES)
def test_app_shape_axis_follows_form(shape_app_run, case_id):
    _case_result(shape_app_run, AXIS_COLUMN, case_id)


@pytest.mark.parametrize('case_id', [f'import-{model}' for model in IMPORTED_FORMS])
def test_app_imported_size_uses_physical_form_label(shape_app_run, case_id):
    _case_result(shape_app_run, IMPORTED_FORM, case_id)


@pytest.mark.parametrize('case_id', AXIS_INPUTS)
def test_app_uniaxial_axis_admission(shape_app_run, case_id):
    _case_result(shape_app_run, AXIS_ADMISSION, case_id)
