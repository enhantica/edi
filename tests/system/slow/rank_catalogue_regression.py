"""Catalogue fits that require the explicit slow scientific cadence."""

import pytest

from tests.system.py.test_rank_catalogue_regression import catalogue_cases, compare_catalogue_fit


@pytest.mark.parametrize(('case', 'surface'), catalogue_cases(slow=True))
def test_catalogue_regression_preserves_pinned_values_and_uncertainties(case, surface, tmp_path):
    compare_catalogue_fit(case, surface, tmp_path)
