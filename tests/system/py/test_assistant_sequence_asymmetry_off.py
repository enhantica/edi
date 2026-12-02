"""Compare the mixed PbSO4 fit with its asymmetry-off FullProf archive."""

import json
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import (
    CASES,
    FULLPROF,
    pbso4_asymmetry_off_banks,
    reduced_interval,
)
from tests.system.py.test_assistant_fit_sequence import archived_path
from tools.checks.cli_projects import fix_asymmetry_off


@pytest.fixture(scope='module')
def staged_asymmetry_off_fit(tmp_path_factory):
    case = 'pd-neut-xray-cwl_pbso4-d1a-lab'
    home = tmp_path_factory.mktemp('asymmetry-off') / 'project'
    shutil.copytree(CASES / case / 'project', home)
    fix_asymmetry_off(home)
    project = edi.Project.load(home)
    archive = FULLPROF / case / 'asymmetry-off'
    reference = json.loads((archive / 'reference.json').read_text(encoding='utf-8'))
    report = project.fit_sequence(
        givens={'subset': [archived_path(project, name) for name in reference['parameter_codes']]}
    )
    return project, home, reference, report


def test_joint_powder_asymmetry_off_matches_mapped_fullprof_values(staged_asymmetry_off_fit):
    project, _, reference, report = staged_asymmetry_off_fit
    mapping = reference['parameter_codes']
    actual = {row['name']: row for row in report['parameters']}
    assert actual.keys() == mapping.keys() and report['n_free'] == reference['n_free'], (
        'The asymmetry-off fit must reproduce the archived independent directions'
    )
    assert project.experiments['lab'].instrument.setup_polarization_coefficient.value == 0.5, (
        'The characteristic X-ray scale conversion requires polarization K = 0.5'
    )
    for name, code in mapping.items():
        expected = reference['fullprof_parameters'][str(code)]
        # FullProf's characteristic-radiation factor is twice the general K = 0.5 factor.
        # The scale and its s.u. transform together. This applies only to the X-ray scale.
        factor = 2 if name == 'lab.linked_structure.pbso4.scale' else 1
        assert actual[name]['value'] == pytest.approx(
            factor * expected['value'], rel=0, abs=factor * max(5e-9, expected['uncertainty'])
        ), f'{name} must agree with the archived asymmetry-off parameter and uncertainty'


def test_joint_powder_asymmetry_off_matches_fullprof_objective(staged_asymmetry_off_fit):
    _, home, reference, report = staged_asymmetry_off_fit
    assert report['rwp'] == pytest.approx(reference['r_wp'], rel=0.05, abs=0), (
        'The asymmetry-off pooled Rwp must match the independent FullProf result'
    )
    banks = {row['name']: row['rwp'] for row in report['banks']}
    assert banks == pytest.approx(reference['r_wp_by_bank'], rel=0.05, abs=0), (
        'Both asymmetry-off bank factors must match their independent FullProf results'
    )

    profiles = pbso4_asymmetry_off_banks(home / 'analysis/analysis.edi')
    points, low, high = reduced_interval(profiles, reference['n_free'])
    assert report['n_points'] == points, (
        'The asymmetry-off fit must use the selected FullProf observation population'
    )
    assert low * 0.99 <= report['reduced_chi_square'] <= high * 1.01, (
        'The asymmetry-off objective must reach the independently replayed profile result'
    )
