"""Nightly WISH magnetic amplitude fit against independent FullProf."""

import numpy as np
import pytest

from tests.fixtures.symmetry_mode_fitting import wish_reference as ref
from tests.system.py.test_wish_mode_fullprof import loaded


def test_wish_fit_by_amplitude_matches_fullprof_standard_uncertainties(tmp_path):
    project, modes = loaded(tmp_path, fixed=False)
    for parameter in project.parameters:
        parameter.free = False
    targets = list(ref.amplitudes().values())
    for parameter, target in zip(modes, targets, strict=True):
        if target['su'] > 0:
            parameter.value *= 0.8
            parameter.free = True
    assert sum(p.free for p in modes) == 14, (
        'The WISH fit varies the fourteen FullProf magnetic amplitudes and keeps its fixed modes'
    )
    project.analysis.fit()
    actual = np.asarray([p.value for p in modes]) / ref.amplitude_scales()
    expected = np.asarray([v['value'] for v in targets])
    sigma = np.asarray([v['su'] for v in targets])
    # Unpolarized intensities identify the magnetic domain only up to global reversal.
    sign = 1 if np.linalg.norm(actual - expected) <= np.linalg.norm(actual + expected) else -1
    errors = abs(sign * actual - expected)
    assert np.all(errors[sigma > 0] <= sigma[sigma > 0]), (
        'Every fitted WISH amplitude matches FullProf within its independent standard uncertainty'
    )
    assert actual[sigma == 0] == pytest.approx(expected[sigma == 0], abs=1e-10), (
        'The WISH amplitude fit preserves the four modes that FullProf held fixed'
    )
