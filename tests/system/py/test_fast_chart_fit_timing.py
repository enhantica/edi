"""Gate each chart tab's actual catch-up versus Adaptive scan overhead."""

import os
from pathlib import Path

import pytest

from tests.fixtures.fast_chart_redraws.measure_fit import measure_fit_tabs


@pytest.mark.parametrize('tab', ['pattern', 'stacked'])
def test_every_pattern_overhead_on_each_actual_chart_tab(tmp_path, tab):
    output = Path(os.environ.get('EDI_CHART_FIT_OUTPUT') or tmp_path)
    # Each tab owns its full sample. Shared setup used to run all 18 app processes
    # before either test could start or report a measurement.
    comparison = measure_fit_tabs(output / tab, tabs=(tab,))['comparisons'][tab]
    assert comparison['tab'] == tab, (
        'A fit timing verdict must retain its actual visible chart tab'
    )
    assert comparison['within_five_percent'], (
        'Display catches up must stay within five percent of Adaptive on each tab/backend: '
        + str(comparison)
    )
