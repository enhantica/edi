"""Check the units and coverage of the independent fit references."""

import hashlib
import json

import pytest

from tests.fixtures.assistant_sequence.oracles import (
    CASES,
    FULLPROF,
    POWDER_PROFILES,
    ROOT,
    beer_banks,
    pbso4_asymmetry_off_banks,
    powder_rows,
    reduced_interval,
    reflection_rows,
)
from tests.system.py.test_assistant_fit_sequence import compare_reference_parameter


@pytest.mark.parametrize('observed_chi', [2.9, 3.0], ids=['lower', 'equal'])
def test_parameter_miss_at_no_higher_objective_reports_a_reference_question(observed_chi):
    with pytest.warns(pytest.PytestWarning, match=r'FullProf reference question') as records:
        compare_reference_parameter(
            'powder-case', 'cell_c', 6.01, pytest.approx(6.0, abs=0.001), (observed_chi, 3.0)
        )
    message = str(records[0].message)
    assert (
        all(field in message for field in ('powder-case', 'cell_c', '6.01', '6.0', 'FullProf 3.0'))
        and f'edi {observed_chi}' in message
    ), 'Each reference question must include the case, parameter, both values and objectives'


def test_parameter_miss_at_higher_objective_fails_inside_the_objective_band():
    with pytest.raises(AssertionError, match=r'out-of-limit parameter.*powder-case cell_c'):
        compare_reference_parameter(
            'powder-case', 'cell_c', 6.01, pytest.approx(6.0, abs=0.001), (3.01, 3.0)
        )


@pytest.mark.parametrize('case', [*POWDER_PROFILES, 'sc-neut-cwl_pr2nio4-5c2'])
def test_fullprof_observations_support_an_independent_reduced_objective(case):
    reference = json.loads((FULLPROF / case / 'reference.json').read_text(encoding='utf-8'))
    rows = (
        powder_rows(case, POWDER_PROFILES[case])
        if case in POWDER_PROFILES
        else reflection_rows(case)
    )
    count, lower, upper = reduced_interval(rows, reference['n_free'])
    assert count > reference['n_free'] and 0 < lower <= upper, (
        'Each archived reference must contain usable residuals and positive degrees of freedom'
    )
    if 'n_points_fitted' in reference:
        assert count == reference['n_points_fitted'], (
            'The residual reader must cover the archived number of fitted measurements'
        )


def test_beer_reference_uses_both_unequal_banks_without_rescaling_the_weights():
    banks = beer_banks()
    assert len(banks) == 2 and all(len(rows) > 2500 for _, _, rows in banks), (
        'The reference must cover the usable observations in both independently fitted banks'
    )
    count, low, high = reduced_interval(banks, 75)
    _, unweighted_low, unweighted_high = reduced_interval(
        [(1.0, precision, rows) for _, precision, rows in banks], 75
    )
    assert count > 75 and 0 < low < high < unweighted_low < unweighted_high, (
        'The independent weighted interval must exclude the unit-weight alternative'
    )


def test_replayed_asymmetry_off_profiles_retain_the_archived_fit():
    fixtures = ROOT / 'tests/fixtures/assistant_sequence/pbso4-asymmetry-off'
    expected = {
        'fit_1.prf': 'f5d866b27ca8210635b20b64b380221a681bca1bf81368f2484bdd3c7f1734b1',
        'fit_2.prf': '198250301e5cbd2bf37fea1f16bfdea2cd33fb6fbbd5b17767a48c337aa70209',
    }
    for name, digest in expected.items():
        assert hashlib.sha256((fixtures / name).read_bytes()).hexdigest() == digest, (
            'The emitted FullProf profile must retain its independently reproduced bytes'
        )
    project = CASES / 'pd-neut-xray-cwl_pbso4-d1a-lab/project'
    banks = pbso4_asymmetry_off_banks(project / 'analysis/analysis.edi')
    points, low, high = reduced_interval(banks, 45)
    _, unit_low, unit_high = reduced_interval(
        [(1.0, precision, rows) for _, precision, rows in banks], 45
    )
    assert [weight for weight, _, _ in banks] == [0.5, 0.5] and points == 8709, (
        'The comparison uses both unmodified observation populations and their configured weights'
    )
    assert low < 4.6665 < high < unit_low < unit_high, (
        'Configured weights must produce the half-scale objective and exclude unit weighting'
    )
