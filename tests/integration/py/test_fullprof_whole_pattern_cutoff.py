"""A peak cut-off of 0, each peak over the whole pattern, reaches FullProf as such."""

import math
from pathlib import Path

import numpy as np
import pytest
from edi import Project

from tests.fixtures.project_exports import powder


def written_width(tmp_path, mode, cutoff):
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, overrides={'_peak_profile.cutoff_widths': cutoff}),
    )
    pcr = Project.load(source).export('FullProf', str(tmp_path / 'fullprof'))
    text = Path(pcr).read_text(encoding='utf-8')
    lines = text.splitlines()
    (at,) = [i for i, line in enumerate(lines) if line.startswith('!') and ' Wdt ' in line]
    names = lines[at].lstrip('!').split()
    return float(lines[at + 1].split()[names.index('Wdt')])


def test_whole_pattern_cutoff_at_a_constant_wavelength(tmp_path):
    # fp2k 8.40 takes Wdt 0 for 3 widths, and draws a LaB6 pattern correctly with 2000.
    # The narrowest peak has the smallest Gaussian width of the fixture as a lower bound.
    u, v, w = (powder.CW_WIDTHS[name] for name in 'uvw')
    narrowest = math.sqrt(w - v**2 / (4 * u))
    width = written_width(tmp_path, 'neutron', 0)
    assert width * narrowest >= 100, 'Each peak reaches over the 100 degrees of the pattern'


def test_whole_pattern_cutoff_in_time_of_flight(tmp_path):
    # fp2k 8.40 with a CeO2 pattern: Wdt 0 draws one point of each peak, 48 the whole pattern,
    # 100 differs from it by 3 of 109135 counts, 250 is still right and 300 gives NaN.
    width = written_width(tmp_path, 'tof', 0)
    assert 48 <= width <= 250, 'The width holds the whole peak and stays below the failing ones'


def test_a_cutoff_above_zero_keeps_its_number(tmp_path):
    assert written_width(tmp_path, 'neutron', 20) == pytest.approx(20), (
        'A constant-wavelength cut-off is the same number of widths in FullProf'
    )


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_whole_pattern_cutoff_read_back_draws_the_same_pattern(tmp_path, mode):
    # A Lorentzian has 2 / (pi n) of its area beyond n / 2 widths on either side, 0.6 % for the
    # 100 widths of a time-of-flight file. Spread over the pattern that is far below 0.1 % of
    # the highest point; at a constant wavelength the pattern ends before the peak does.
    # A finite cut-off also draws the tail of the line at 4969 microseconds, just before the data;
    # a cut-off of 0 draws only lines inside them. The comparison starts where it has faded.
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, overrides={'_peak_profile.cutoff_widths': 0}),
    )
    project = Project.load(source)
    pcr = project.export('FullProf', str(tmp_path / 'fullprof'))
    patterns = []
    for each in (project, Project.load(str(pcr))):
        each.analysis.calculate()
        data = each.experiments[0].data
        inside = np.asarray(data.axis()) >= (5200 if mode == 'tof' else 0)
        patterns.append(np.asarray(data.intensity_calc)[inside])
    own, back = patterns
    assert own.max() > 2 * own.min(), 'The pattern has peaks'
    np.testing.assert_allclose(
        back,
        own,
        rtol=0,
        atol=1e-3 * own.max(),
        err_msg='The pattern read back is the exported one within 0.1 % of its highest point',
    )
