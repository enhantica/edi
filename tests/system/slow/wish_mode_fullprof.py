"""Full-resolution powder intensity comparisons for the nightly WISH banks."""

import pytest

from tests.system.py.test_wish_mode_fullprof import (
    calculate_fixed_project,
    compare_fixed_intensities,
)


@pytest.fixture(scope='module')
def fixed_project(tmp_path_factory):
    return calculate_fixed_project(tmp_path_factory.mktemp('wish-fixed'))


@pytest.mark.parametrize('bank', [5, 3, 2])
def test_wish_calculated_intensities_match_fullprof_at_fixed_amplitudes(fixed_project, bank):
    compare_fixed_intensities(fixed_project, bank)
