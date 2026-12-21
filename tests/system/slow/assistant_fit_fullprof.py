"""Nightly full-project comparisons for the longer FullProf fits."""

import pytest

from tests.system.py.test_assistant_fit_fullprof import SLOW_CASES, check_fullprof_population


@pytest.mark.parametrize('case', SLOW_CASES)
def test_standard_fit_adopts_fullprof_parameter_population(case, tmp_path):
    check_fullprof_population(case, tmp_path)
