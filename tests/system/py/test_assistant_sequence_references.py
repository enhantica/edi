"""Check the units and coverage of the independent fit references."""

import json

import pytest

from tests.fixtures.assistant_sequence.oracles import (
    FULLPROF,
    POWDER_PROFILES,
    beer_banks,
    powder_rows,
    reduced_interval,
    reflection_rows,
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
