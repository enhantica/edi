"""Compare the mixed PbSO4 fit with its asymmetry-off FullProf archive."""

import json
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import (
    CASES,
    FULLPROF,
    pbso4_asymmetry_off_banks,
    reduced_reference,
)
from tests.system.py.test_assistant_fit_sequence import (
    archived_path,
    check_reference_objective,
    compare_reference_parameter,
    current_archive_name,
)
from tools.checks.cli_projects import fix_asymmetry_off

CASE = 'pd-neut-xray-cwl_pbso4-d1a-lab'


@pytest.fixture(scope='module')
def staged_asymmetry_off_fit(tmp_path_factory):
    home = tmp_path_factory.mktemp('asymmetry-off') / 'project'
    shutil.copytree(CASES / CASE / 'project', home)
    fix_asymmetry_off(home)
    project = edi.Project.load(home)
    archive = FULLPROF / CASE / 'asymmetry-off'
    reference = json.loads((archive / 'reference.json').read_text(encoding='utf-8'))
    report = project.fit_sequence(
        givens={'subset': [archived_path(project, name) for name in reference['parameter_codes']]}
    )
    profiles = pbso4_asymmetry_off_banks(home / 'analysis/analysis.edi')
    assert report['status'] == 'completed', (
        f'The mapped asymmetry-off subset must reach a completed fit: {report["reason"]}'
    )
    # crysta weights datasets by ratio, normalized over the fitted points, also for equal
    # bank weights.
    point_count = sum(len(rows) for _, _, rows in profiles)
    mean_weight = sum(weight * len(rows) for weight, _, rows in profiles) / point_count
    normalized = [(weight / mean_weight, step, rows) for weight, step, rows in profiles]
    return project, reference, report, reduced_reference(normalized, reference['n_free'])


def test_joint_powder_asymmetry_off_matches_mapped_fullprof_values(staged_asymmetry_off_fit):
    project, reference, report, objective = staged_asymmetry_off_fit
    mapping = {
        current_archive_name(name): code for name, code in reference['parameter_codes'].items()
    }
    actual = {row['name']: row for row in report['parameters']}
    assert actual.keys() == mapping.keys() and report['n_free'] == reference['n_free'], (
        'The asymmetry-off fit must reproduce the archived independent directions'
    )
    assert project.experiments['lab'].instrument.setup_polarization_coefficient.value == 0.5, (
        'The characteristic X-ray scale conversion requires polarization K = 0.5'
    )
    check_reference_objective(report, objective)
    for name, code in mapping.items():
        expected = reference['fullprof_parameters'][str(code)]
        # FullProf's characteristic-radiation factor is twice the general K = 0.5 factor.
        # The scale and its s.u. transform together. This applies only to the X-ray scale.
        factor = 2 if name == 'lab.linked_structure.pbso4.scale' else 1
        limit = pytest.approx(
            factor * expected['value'], rel=0, abs=factor * max(5e-9, expected['uncertainty'])
        )
        compare_reference_parameter(
            f'{CASE}/asymmetry-off',
            name,
            actual[name]['value'],
            limit,
            (report['reduced_chi_square'], objective.value),
        )


def test_joint_powder_asymmetry_off_matches_fullprof_objective(staged_asymmetry_off_fit):
    _, reference, report, objective = staged_asymmetry_off_fit
    assert report['rwp'] == pytest.approx(reference['r_wp'], rel=0.05, abs=0), (
        'The asymmetry-off pooled Rwp must match the independent FullProf result'
    )
    banks = {row['name']: row['rwp'] for row in report['banks']}
    assert banks == pytest.approx(reference['r_wp_by_bank'], rel=0.05, abs=0), (
        'Both asymmetry-off bank factors must match their independent FullProf results'
    )

    check_reference_objective(report, objective)
