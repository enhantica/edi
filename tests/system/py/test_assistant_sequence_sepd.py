"""Use one staged SEPD fit for the independent parameter and objective checks."""

import json

import pytest

from tests.fixtures.assistant_sequence.oracles import (
    CASES,
    FULLPROF,
    POWDER_PROFILES,
    powder_rows,
    reduced_interval,
)
from tests.system.py.test_assistant_fit_sequence import (
    archived_path,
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
    return report, names


def test_sepd_sequence_matches_the_independent_free_values(staged_sepd_fit):
    report, names = staged_sepd_fit
    quantities = json.loads((CASES / CASE / 'expected.json').read_text(encoding='utf-8'))[
        'quantities'
    ]
    assert report['n_free'] == quantities['n_free']['value'], (
        'The SEPD sequence must retain the independent FullProf free population'
    )
    check_reference_values(report, quantities, names, CASE)


def test_sepd_sequence_matches_the_independent_reduced_objective(staged_sepd_fit):
    report, names = staged_sepd_fit
    banks = powder_rows(CASE, POWDER_PROFILES[CASE])
    count, lower, upper = reduced_interval(banks, len(names))
    assert report['n_points'] == count, 'The SEPD fit must use every matched FullProf observation'
    assert lower * 0.99 <= report['reduced_chi_square'] <= upper * 1.01, (
        'The matched SEPD fit must reach the independently pooled N minus P interval'
    )
