"""Catalogue fits that require the explicit slow scientific cadence."""

import pytest

from tests.system.py.test_rank_catalogue_regression import (
    bounded_cases,
    catalogue_cases,
    compare_both_programs,
    compare_catalogue_fit,
)


@pytest.mark.parametrize(('case', 'surface'), catalogue_cases(slow=True))
def test_catalogue_regression_preserves_pinned_values_and_uncertainties(case, surface, tmp_path):
    compare_catalogue_fit(case, surface, tmp_path)


@pytest.mark.parametrize('case', list(bounded_cases(slow=True)))
def test_both_programs_end_a_catalogue_fit_at_the_same_numbers(case, tmp_path):
    compare_both_programs(case, tmp_path)
