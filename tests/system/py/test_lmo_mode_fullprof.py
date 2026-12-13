"""LaMnO₃ intensities and seven displacements against independent FullProf output."""

import hashlib
import json
import re
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[2] / 'fixtures/symmetry_mode_fitting/lmo'
STEM = 'LMO_Modes_Pnma'


def model(tmp_path, run):
    control = tmp_path / f'{STEM}.pcr'
    shutil.copyfile(ROOT / f'{run}.pcr', control)
    shutil.copyfile(ROOT / 'lamn_3t2.dat', tmp_path / 'lamn_3t2.dat')
    return edi.Project.load(control)


def reference_profile():
    lines = (ROOT / f'{STEM}.prf').read_text().splitlines()
    start = next(i + 1 for i, line in enumerate(lines) if 'Yobs\tYcal' in line)
    count = int(lines[1].split()[1])
    rows = np.array([line.split()[:5] for line in lines[start : start + count]], dtype=float)
    return rows[(rows[:, 0] > 11.0) & (rows[:, 0] < 125.0)]


def amplitude_scale():
    """Cartesian norm of each published displacement over the crystallographic cell."""
    control = (ROOT / 'fixed.pcr').read_text().splitlines()
    cell_index = next(i + 1 for i, line in enumerate(control) if '#Cell Info' in line)
    cell = np.array(control[cell_index].split()[:3], dtype=float)
    vector_index = next(i for i, line in enumerate(control) if line.startswith('V_MODES'))
    count = int(control[vector_index].split()[1])
    vectors = control[vector_index + 2 : vector_index + 2 + count]
    # The FullProf summary reports these multiplicities for the Pnma sites.
    multiplicity = {'La': 4, 'Mn': 4, 'O1': 8, 'O2': 4}
    squares = np.zeros(7)
    for line in vectors:
        mode, atom, _, *coordinates, coefficient = line.split()
        shift = float(coefficient) * cell * np.array(coordinates, dtype=float)
        squares[int(mode) - 1] += multiplicity[atom] * (shift @ shift)
    return np.sqrt(squares)


def refit_targets():
    summary = (ROOT / 'fit.sum').read_text()
    rows = re.findall(r'(?m)^\s*Q([1-7])_\S+\s+(-?[\d.]+)\s+([\d.]+)\s*$', summary)
    assert [int(number) for number, _, _ in rows] == list(range(1, 8)), (
        'The independent FullProf summary identifies each refitted mode exactly once'
    )
    return np.array([[float(value), float(sigma)] for _, value, sigma in rows]).T


def test_lmo_fullprof_reference_retains_capture_and_positive_uncertainties():
    manifest = json.loads((ROOT / 'manifest.json').read_text())
    for name, expected in manifest['files'].items():
        assert hashlib.sha256((ROOT / name).read_bytes()).hexdigest() == expected, (
            'The FullProf reference control, observations, profile and refit retain their bytes'
        )
    _, sigma = refit_targets()
    assert np.all(sigma > 0), 'The seven FullProf amplitudes have positive measured uncertainties'
    expected = reference_profile()
    assert len(expected) > 2000 and np.all(np.diff(expected[:, 0]) > 0), (
        'The independent LMO profile has distinct, ordered channels in the included interval'
    )
    assert np.all(amplitude_scale() > 0), (
        'Every independent mode vector has a positive Cartesian normalization'
    )


def test_lmo_fixed_amplitude_profile_matches_fullprof_on_included_channels(tmp_path):
    project = model(tmp_path, 'fixed')
    project.analysis.calculate()
    data = project.experiments[0].data
    observed_grid = np.asarray(data.two_theta)
    included = (observed_grid > 11) & (observed_grid < 125)
    reference = reference_profile()
    calculated = np.asarray(data.intensity_calc)[included]
    assert observed_grid[included] == pytest.approx(reference[:, 0], abs=5e-5, rel=0), (
        'Every included LaMnO₃ channel matches the independently printed FullProf grid'
    )
    assert np.all(np.isfinite(calculated)), 'Every included LaMnO₃ calculated intensity is finite'
    signal = reference[:, 2] - reference[:, 4]
    delta = calculated - reference[:, 2]
    assert np.linalg.norm(delta) <= 0.01 * np.linalg.norm(signal), (
        'The fixed-amplitude LaMnO₃ profile meets the one-percent FullProf signal bound'
    )
    dominant = reference[np.argmax(signal), 0]
    peak = np.abs(reference[:, 0] - dominant) <= 0.25
    assert np.linalg.norm(delta[peak]) <= 0.01 * np.linalg.norm(signal[peak]), (
        'The dominant LaMnO₃ reflection meets the same bound without rescaling its intensity'
    )


def test_lmo_displacive_amplitude_refit_matches_fullprof_standard_uncertainties(tmp_path):
    project = model(tmp_path, 'fit')
    modes = [
        parameter
        for parameter in project.parameters
        if parameter.name == 'value' and 'displacive' in parameter.description
    ]
    assert len(modes) == 7 and all(parameter.free for parameter in modes), (
        'The product reads all seven independently coded LaMnO₃ displacement amplitudes'
    )
    assert sum(parameter.free for parameter in project.parameters) == len(modes), (
        'The LMO comparison only fits the seven directions FullProf varied'
    )
    expected, sigma = refit_targets()
    scales = amplitude_scale()
    starts = np.array([parameter.value for parameter in modes]) / scales
    assert np.all(np.abs(starts - expected) > sigma), (
        'Every amplitude begins outside its independently refitted uncertainty'
    )
    project.analysis.fit()
    fitted = np.array([parameter.value for parameter in modes]) / scales
    assert np.all(np.abs(fitted - expected) <= sigma), (
        'Each shifted-start LMO fit agrees with FullProf within its own standard uncertainty'
    )
