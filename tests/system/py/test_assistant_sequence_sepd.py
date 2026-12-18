"""Use one staged SEPD fit for the independent parameter and objective checks."""

import json

import pytest

from tests.fixtures.assistant_sequence.oracles import (
    CASES,
    FULLPROF,
)
from tests.system.py.test_assistant_fit_sequence import (
    archived_path,
    catalogue_reference_objective,
    check_reference_objective,
    check_reference_values,
    load_case,
)

CASE = 'pd-neut-tof_si-sepd'


@pytest.fixture(scope='module')
def staged_sepd_fit(tmp_path_factory):
    project = load_case(tmp_path_factory.mktemp('sequence-sepd'), CASE)
    reference = json.loads((FULLPROF / CASE / 'reference.json').read_text(encoding='utf-8'))
    names = reference['parameter_codes']
    report = project.fit_sequence(
        givens={'subset': [archived_path(project, name) for name in names]}
    )
    assert report['status'] == 'completed', (
        f'The mapped SEPD subset must reach a completed fit: {report["reason"]}'
    )
    return report, names, catalogue_reference_objective(CASE, len(names))


def test_sepd_sequence_matches_the_independent_free_values(staged_sepd_fit):
    report, names, objective = staged_sepd_fit
    quantities = json.loads((CASES / CASE / 'expected.json').read_text(encoding='utf-8'))[
        'quantities'
    ]
    assert report['n_free'] == quantities['n_free']['value'], (
        'The SEPD sequence must retain the independent FullProf free population'
    )
    check_reference_objective(report, objective)
    check_reference_values(report, quantities, names, CASE, objective.value)


def test_sepd_sequence_matches_the_independent_reduced_objective(staged_sepd_fit):
    report, _, objective = staged_sepd_fit
    check_reference_objective(report, objective)
