"""Neutron time-of-flight projects of iron with a known truth, for the groups of Auto fit.

The peak shape is that of the textbook formula in tests/fixtures/auto_fit_rule/patterns.py: two
exponentials, the rise and the decay of the pulse, folded with a Gaussian. Absorption
in a cylinder, in proportion to the wavelength: A. W. Hewat, Acta Cryst. A35, 248 (1979).
"""

from pathlib import Path

import numpy as np

from tests.fixtures.auto_fit_negative.projects import cylinder_by_time
from tests.fixtures.auto_fit_rule import patterns

ROOT = Path(__file__).parents[3]
TIMES = np.arange(7500.0, 22000.0, 10.0)
CELL = 2.886
PROFILE = 'experiment.instrument_profile.'
TRUTH = {
    'scale': 9000.0,
    'a': 2.886,
    'adp_iso': 0.5,
    'offset': 3.0,
    'level': 20.0,
    'rise_0': 0.03,
    'rise_1': 0.04,
    'decay_0': 0.015,
    'decay_1': 0.02,
    'sigma_0': 60.0,
    'sigma_1': 100.0,
    'sigma_2': 60.0,
}
START = TRUTH | {
    'scale': 8500.0,
    'a': 2.8866,
    'adp_iso': 0.55,
    'offset': 0.0,
    'level': 22.0,
    'rise_0': 0.033,
    'rise_1': 0.044,
    'decay_0': 0.0165,
    'decay_1': 0.022,
    'sigma_1': 120.0,
}
# Each pattern: the absorption coefficient times the radius for 1 angstrom, and how many times the
# counts of TRUTH were measured. The loss of the last one is well determined and very small.
PATTERNS = {'pulsed': (0.0, 1), 'pulsed-absorbed': (0.32, 1), 'pulsed-hardly': (0.02, 20)}
PULSE = {
    'rise_0': PROFILE + 'rise_alpha_0',
    'rise_1': PROFILE + 'rise_alpha_1',
    'decay_0': PROFILE + 'decay_beta_0',
    'decay_1': PROFILE + 'decay_beta_1',
}
# What the calibration of the instrument gives.
CALIBRATION = {
    'experiment.instrument.calib_d_to_tof_linear',
    'experiment.instrument.calib_d_to_tof_quadratic',
    'experiment.instrument.calib_d_to_tof_reciprocal',
}


def _counted(values, times):
    return values | {name: values[name] * times for name in ('scale', 'level')}


def _truth(name):
    loss, times = PATTERNS[name]
    return _counted(TRUTH, times) | ({'loss': loss} if loss else {})


def calculate(**v):
    """Return the pattern at TIMES for the values named in TRUTH."""
    # Down to half the shortest time: no shorter peak reaches the pattern.
    peaks = []
    for d, count in patterns.reflections(TIMES[0] / patterns.DIFC / 2):
        own = d * v['a'] / CELL
        strength = count * patterns.intensity(own, v['adp_iso'])
        peaks.append((own, strength * cylinder_by_time(own, v.get('loss', 0.0))))
    return patterns.time_of_flight(
        TIMES - v['offset'],
        peaks,
        scale=v['scale'],
        background=v['level'],
        rise=(v['rise_0'], v['rise_1']),
        decay=(v['decay_0'], v['decay_1']),
        sigma=(v['sigma_0'], v['sigma_1'], v['sigma_2']),
    )


def observations(name='pulsed'):
    """Return the pattern of the truth, each point off by one sigma, up and down in turn."""
    pure = calculate(**_truth(name))
    sigma = np.sqrt(pure)
    return pure + sigma * np.where(np.arange(len(pure)) % 2, -1.0, 1.0), sigma


def best(name='pulsed'):
    """Fit every term, the absorption where there is one.

    Return the values, their uncertainties and the sum of squares.
    """
    return patterns.least_squares(calculate, _truth(name), *observations(name))


def project_files(name='pulsed', *, start=None, measured=None):
    """Return the project's files by their path; nothing in them is marked free.

    `start` and `measured`, the pattern with its uncertainties, take the place of the named ones.
    """
    rows = '\n'.join(
        f'{time:.10g} {value:.10g} {sigma:.10g}'
        for time, value, sigma in zip(TIMES, *(measured or observations(name)), strict=True)
    )
    v = start or _counted(START, PATTERNS[name][1])
    experiment = f"""data_bank

_edi.schema_version 6

_experiment_type.sample_form powder
_experiment_type.beam_mode "time-of-flight"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_experiment_type.polarisation unpolarised

_scattering_source.neutron_scattering_length sears1992

_peak_profile.cutoff_widths 1000
_peak_profile.function tof_jorgensen
_instrument_profile.rise_alpha_0 {v['rise_0']}
_instrument_profile.rise_alpha_1 {v['rise_1']}
_instrument_profile.decay_beta_0 {v['decay_0']}
_instrument_profile.decay_beta_1 {v['decay_1']}
_instrument_profile.broad_gauss_sigma_0 {v['sigma_0']}
_instrument_profile.broad_gauss_sigma_1 {v['sigma_1']}
_instrument_profile.broad_gauss_sigma_2 {v['sigma_2']}
_instrument.setup_twotheta_bank {patterns.BANK}
_instrument.calib_d_to_tof_offset {v['offset']}
_instrument.calib_d_to_tof_linear {patterns.DIFC}
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0

loop_
_linked_structure.structure_id
_linked_structure.scale
fe {v['scale']}

_background.type polynomial
_background.origin 5
_background_estimate.mode manual

loop_
_background.id
_background.order
_background.coef
1 0 {v['level']}

loop_
_data.time_of_flight
_data.intensity_meas
_data.intensity_meas_su
{rows}
"""
    source = ROOT / 'tests/fixtures/projects/pd-neut-tof_fe_pseudo-voigt/project/structures/fe.edi'
    structure = source.read_text(encoding='utf-8').replace('1.71513', str(v['adp_iso']))
    texts = {
        'project.edi': '_edi.schema_version 3\n\n_metadata.name pulsed\n',
        'structures/fe.edi': structure.replace(f' {CELL}', f' {v["a"]}'),
        'experiments/bank.edi': experiment,
        'analysis/analysis.edi': '_edi.schema_version 3\n\n_fitting_mode.type single\n',
    }
    return {path: text.encode() for path, text in texts.items()}
