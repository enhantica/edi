"""Compare one staged PbSO4 lab fit with the independent FullProf result."""

import pytest

from tests.system.py.test_assistant_fit_sequence import (
    catalogue_reference_objective,
    check_reference_objective,
    check_reference_values,
    fit_reference_case,
)

CASE = 'pd-xray-cwl_pbso4-lab'


@pytest.fixture(scope='module')
def staged_pbso4_lab_fit(tmp_path_factory):
    report, quantities, names, _ = fit_reference_case(tmp_path_factory.mktemp('pbso4-lab'), CASE)
    objective = catalogue_reference_objective(CASE, report['n_free'])
    return report, quantities, names, objective


def test_pbso4_lab_matches_reference_parameters(staged_pbso4_lab_fit):
    report, quantities, names, objective = staged_pbso4_lab_fit
    check_reference_objective(report, objective)
    check_reference_values(report, quantities, names, CASE, objective.value)


def test_pbso4_lab_matches_reference_objective(staged_pbso4_lab_fit):
    report, _, _, objective = staged_pbso4_lab_fit
    check_reference_objective(report, objective)
