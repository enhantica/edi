"""Verify the final magnetic stage against the measured Co₂SiO₄ case."""

import json
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES
from tests.system.py.test_assistant_fit_sequence import load_case
from tools.checks.cli_projects import form_factor_j0

COSIO = 'pd-neut-cwl_cosio-d20_2k'
LBCO = 'pd-neut-cwl_lbco-hrpt'
MOMENTS = {
    'Co1.crystalaxis_x',
    'Co1.crystalaxis_y',
    'Co1.crystalaxis_z',
    'Co2.crystalaxis_y',
}
J2 = 'Co.j2_coefficient'


@pytest.mark.parametrize(
    ('case', 'phase', 'magnetic'),
    [(COSIO, 'cosio', True), (LBCO, 'lbco', False)],
    ids=['magnetic', 'nonmagnetic'],
)
def test_sequence_plans_a_final_magnetic_stage_only_for_magnetic_cases(
    tmp_path, case, phase, magnetic
):
    project = load_case(tmp_path, case)
    held_scale = f'experiment.linked_structures[{phase}].scale'
    iterations = []
    report = project.fit_sequence(
        givens={'subset': [held_scale], 'fixed': [held_scale]},
        on_iteration=lambda record: iterations.append(record.iteration),
    )
    order = [stage['name'] for stage in report['stages']]
    assert (
        report['status'] == 'refused'
        and report['reason'] == 'no_eligible_parameter'
        and not iterations
        and 'scale' in order
        and 'coordinates' in order
    ), 'Holding the only eligible direction must expose the actual stage plan without fitting'
    assert (order.count('magnetic'), order[-1] == 'magnetic') == (int(magnetic), magnetic), (
        'The magnetic case must end with one magnetic stage and the nuclear case must omit it'
    )


@pytest.fixture(scope='module')
def cosio_dipole_report(tmp_path_factory):
    project = load_case(tmp_path_factory.mktemp('cosio-dipole'), COSIO)
    return project.fit_sequence()


@pytest.fixture
def cosio_catalogue():
    return json.loads((CASES / COSIO / 'expected.json').read_text(encoding='utf-8'))


def test_cosio_dipole_sequence_reaches_the_published_objective_regression_pin(
    cosio_dipole_report, cosio_catalogue
):
    report = cosio_dipole_report
    quantities = cosio_catalogue['quantities']
    objective = quantities['reduced_chi_square']
    assert objective['kind'] == 'regression-pin', (
        'The dipole objective comes from the published edi fit and is a regression pin'
    )
    assert report['reduced_chi_square'] == pytest.approx(
        objective['value'], rel=objective['tol_rel'] or 0, abs=objective['tol_abs'] or 0
    ), 'The default CoSiO sequence must reach the published reduced chi-square pin'
    assert report['n_free'] == quantities['n_free']['value'], (
        'The default CoSiO sequence must retain the independent catalogue free count'
    )


def magnetic_values(report):
    return {
        row['name'].split('.', maxsplit=2)[2]: row['value']
        for row in report['parameters']
        if row['stage'] == 'magnetic'
    }


def test_cosio_dipole_sequence_fits_the_freed_moments_and_coefficient(cosio_dipole_report):
    report = cosio_dipole_report
    assert report['status'] == 'completed' and report['stages'][-1]['name'] == 'magnetic', (
        'The default sequence must settle at the end of its magnetic stage'
    )
    assert magnetic_values(report).keys() == {*MOMENTS, J2}, (
        'The dipole fit must publish the four free moment components and the freed Co j2'
    )


def test_cosio_dipole_leaves_active_fixed_coefficient_and_other_moments_held(tmp_path):
    project = load_case(tmp_path, COSIO)
    for parameter in project.parameters:
        parameter.free = False
    project.structure.atom_site_moment['Co1'].crystalaxis_y.free = True
    factor = project.structure.magnetic_form_factor['Co'].j2_coefficient
    factor.value = 0.5
    report = project.fit_sequence()
    assert report['status'] == 'completed' and magnetic_values(report).keys() == {
        'Co1.crystalaxis_y'
    }, 'Only the project-freed component may enter the dipole magnetic fit'
    assert not factor.free and factor.value == 0.5, (
        'An active dipole coefficient held by the project must stay fixed at its supplied value'
    )


def test_cosio_j0_sequence_matches_the_independent_fullprof_moments(tmp_path, cosio_catalogue):
    destination = tmp_path / 'project'
    shutil.copytree(CASES / COSIO / 'project', destination)
    form_factor_j0(destination)
    report = edi.Project.load(destination).fit_sequence()
    values = magnetic_values(report)
    limits = cosio_catalogue['variants']['form-factor-j0']['quantities']
    assert report['status'] == 'completed' and values.keys() == MOMENTS, (
        'The FullProf j0 variant must fit the four moments with its form-factor coefficient held'
    )
    values['rwp'] = report['rwp']
    for label, limit in limits.items():
        name = label.removeprefix('param.').removesuffix('.value')
        assert limit['kind'] == 'reference', (
            'Every j0 comparison must use an independent reference'
        )
        assert values[name] == pytest.approx(
            limit['value'], rel=limit['tol_rel'] or 0, abs=limit['tol_abs'] or 0
        ), f'{name} must agree with the FullProf j0 fit within the catalogue tolerance'
