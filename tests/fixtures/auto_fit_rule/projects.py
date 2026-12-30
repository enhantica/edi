"""Projects with a known truth for the Auto fit rule, and what a fit of them can reach.

A term below two standard uncertainties is held only where the fit stays as good: F of the fit
with it held stays below 4 for each held term (ADR-0124). Each case states the truth, the values
the project starts from and the terms that are free. The best fit is computed here, by least
squares on the textbook formulas in patterns.py, so no number comes from the program under test.
"""

import math
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from tests.fixtures.auto_fit_rule import patterns

ROOT = Path(__file__).parents[3]
PROFILE = 'experiment.instrument_profile.'
SCALE = 'experiment.linked_structures[fe].scale'
ADP = 'structure.atom_sites[Fe].adp_iso'
PATHS = {
    'scale': SCALE,
    'adp_iso': ADP,
    'w': PROFILE + 'broad_gauss_w',
    'x': PROFILE + 'broad_lorentz_x',
    'y': PROFILE + 'broad_lorentz_y',
    'rise_0': PROFILE + 'rise_alpha_0',
    'sigma_1': PROFILE + 'broad_gauss_sigma_1',
    'sigma_2': PROFILE + 'broad_gauss_sigma_2',
}
ANGLES = np.round(np.arange(50, 110.01, 0.2), 4)
TIMES = np.arange(9000.0, 22000.0, 20.0)
CRYSTAL = tuple(spacing for spacing, _ in patterns.reflections(0.55))


D_MIN = {'angle': patterns.WAVELENGTH / 2 * 1.0001, 'time': TIMES[0] / patterns.DIFC * 0.9}


def _angle(*, w, x, y, adp_iso, **v):
    peaks = patterns.strengths(D_MIN['angle'], adp_iso)
    return patterns.constant_wavelength(
        ANGLES, peaks, background=20, gauss=(0, 0, w), lorentz=(x, y), **v
    )


def _time(*, rise_0, rise_1, sigma_0, sigma_1, sigma_2, adp_iso, **v):
    return patterns.time_of_flight(
        TIMES,
        patterns.strengths(D_MIN['time'], adp_iso),
        background=20,
        rise=(rise_0, rise_1),
        decay=(0.03, 0),
        sigma=(sigma_0, sigma_1, sigma_2),
        **v,
    )


def _crystal(**v):
    return patterns.single_crystal(CRYSTAL, **v)


@dataclass(frozen=True, eq=False)
class Case:
    kind: str
    truth: dict
    start: dict
    free: tuple
    weak: tuple
    errors: float = 1
    calculate: object = field(init=False)

    def __post_init__(self):
        models = {'angle': _angle, 'time': _time, 'crystal': _crystal}
        object.__setattr__(self, 'calculate', models[self.kind])

    def observations(self):
        """Return the pattern of the truth, each point off by one sigma, up and down in turn."""
        pure = self.calculate(**self.truth)
        sigma = self.errors * np.maximum(1, np.sqrt(np.abs(pure)))
        return pure + sigma * np.where(np.arange(len(pure)) % 2, -1.0, 1.0), sigma

    def sum_at(self, **values):
        observed, sigma = self.observations()
        left = (observed - self.calculate(**self.start | values)) / sigma
        return float(left @ left)

    def best(self, **held):
        """Fit the free terms but the held ones; return values, uncertainties and sum."""
        fixed = {k: v for k, v in self.start.items() if k not in self.free} | held
        names = [name for name in self.free if name not in held]

        def model(**values):
            return self.calculate(**fixed | values)

        return patterns.least_squares(
            model, {name: self.truth[name] for name in names}, *self.observations()
        )

    def f_at(self, total, held):
        """Return F of a fit that ends at `total` with `held` terms fewer than the best fit."""
        points = len(self.observations()[0])
        return patterns.f_ratio(total, self.best()[2], points, len(self.free), max(held, 1))


ANGLE = {'scale': 30.0, 'adp_iso': 0.5, 'w': 0.05, 'x': 0.0, 'y': 0.0}
TIME = {
    'scale': 300.0,
    'adp_iso': 0.5,
    'rise_0': 0.1,
    'rise_1': 0.0,
    'sigma_0': 100.0,
    'sigma_1': 500.0,
    'sigma_2': 0.0,
}
CASES = {
    # A term the pattern does not need.
    'angle-weak': Case(
        'angle',
        ANGLE | {'w': 0.2, 'x': 0.0015},
        ANGLE | {'w': 0.2, 'scale': 28.0},
        ('scale', 'x'),
        ('x',),
    ),
    'time-weak': Case(
        'time',
        TIME | {'sigma_2': 12.0},
        TIME | {'scale': 280.0},
        ('scale', 'sigma_1', 'sigma_2'),
        ('sigma_2',),
    ),
    # Close to zero within its uncertainty, far from the value the project has.
    'angle-far': Case(
        'angle',
        ANGLE | {'adp_iso': 0.05},
        ANGLE | {'scale': 28.0},
        ('scale', 'adp_iso'),
        ('adp_iso',),
    ),
    'time-far': Case(
        'time',
        TIME | {'adp_iso': 0.05},
        TIME | {'scale': 280.0},
        ('scale', 'adp_iso'),
        ('adp_iso',),
    ),
    'crystal-far': Case(
        'crystal',
        {'scale': 100.0, 'adp_iso': 0.02},
        {'scale': 95.0, 'adp_iso': 0.5},
        ('scale', 'adp_iso'),
        ('adp_iso',),
    ),
    # A displacement the pattern does not tell. No model does without it, so it stays fitted.
    'crystal-small': Case(
        'crystal',
        {'scale': 100.0, 'adp_iso': 0.02},
        {'scale': 95.0, 'adp_iso': 0.0},
        ('scale', 'adp_iso'),
        ('adp_iso',),
    ),
    # So fast a rise that its value is uncertain, while a rise of zero takes the peaks away.
    'time-zero': Case(
        'time',
        TIME | {'rise_0': 1.0, 'rise_1': 0.02},
        TIME | {'scale': 280.0, 'rise_0': 0.3, 'rise_1': 0.02},
        ('scale', 'rise_0'),
        ('rise_0',),
    ),
    # The same from a project whose rise is zero.
    'time-none': Case(
        'time',
        TIME | {'rise_0': 1.0, 'rise_1': 0.02},
        TIME | {'scale': 280.0, 'rise_0': 0.0, 'rise_1': 0.02},
        ('scale', 'rise_0'),
        ('rise_0',),
    ),
    # A Lorentzian term below zero is held at zero, whatever that costs (the rule on signs). From
    # the best fit, this ends above the start: by far, and by about one percent.
    'angle-negative': Case(
        'angle',
        ANGLE | {'w': 0.2, 'x': -0.0065, 'y': 0.06},
        ANGLE | {'w': 0.2, 'x': -0.0065, 'y': 0.06},
        ('scale', 'x'),
        ('x',),
    ),
    'angle-slightly-negative': Case(
        'angle',
        ANGLE | {'w': 0.2, 'x': -0.0042, 'y': 0.06},
        ANGLE | {'w': 0.2, 'x': -0.0042, 'y': 0.06},
        ('scale', 'x'),
        ('x',),
    ),
    # Two terms, each within its uncertainty of zero while the other is free, together clear.
    'angle-pair': Case(
        'angle',
        ANGLE | {'x': 0.011, 'y': 0.0075},
        ANGLE | {'scale': 28.0, 'x': 0.01, 'y': 0.01},
        ('scale', 'x', 'y'),
        ('x', 'y'),
    ),
    'time-pair': Case(
        'time',
        TIME | {'sigma_1': 45.0, 'sigma_2': 11.0},
        TIME | {'scale': 280.0, 'sigma_1': 60.0, 'sigma_2': 10.0},
        ('scale', 'sigma_1', 'sigma_2'),
        ('sigma_1', 'sigma_2'),
    ),
}
# What ends the name of a project with the pattern of a case two times.
TWICE = '-twice'
WEAK = [name for name in CASES if name.endswith('-weak')]
NEEDED = [name for name in CASES if name.endswith(('-far', '-zero', '-none'))]
SMALL = [name for name in CASES if 'adp_iso' in CASES[name].weak]
PAIRS = [name for name in CASES if name.endswith('-pair')]


def _experiment(beam, value, observations, instrument, columns, axis):
    """Return a powder experiment with the given measured pattern."""
    rows = '\n'.join(
        f'{x:.10g} {value:.10g} {sigma:.10g}'
        for x, value, sigma in zip(axis, *observations, strict=True)
    )
    return f"""data_bank

_edi.schema_version 6

_experiment_type.sample_form powder
_experiment_type.beam_mode "{beam}"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_experiment_type.polarisation unpolarised

_scattering_source.neutron_scattering_length sears1992

_peak_profile.cutoff_widths 1000
{instrument}
loop_
_linked_structure.structure_id
_linked_structure.scale
fe {value['scale']}

_background.type polynomial
_background.origin 5
_background_estimate.mode manual

loop_
_background.id
_background.order
_background.coef
1 0 20

loop_
{columns}
_data.intensity_meas
_data.intensity_meas_su
{rows}
"""


def _angle_file(value, observations):
    instrument = f"""_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u 0
_instrument_profile.broad_gauss_v 0
_instrument_profile.broad_gauss_w {value['w']}
_instrument_profile.broad_lorentz_x {value['x']}
_instrument_profile.broad_lorentz_y {value['y']}
_instrument.setup_wavelength {patterns.WAVELENGTH}
_instrument.calib_twotheta_offset 0
"""
    return _experiment(
        'constant wavelength', value, observations, instrument, '_data.two_theta', ANGLES
    )


def _time_file(value, observations):
    instrument = f"""_peak_profile.function tof_jorgensen
_instrument_profile.rise_alpha_0 {value['rise_0']}
_instrument_profile.rise_alpha_1 {value['rise_1']}
_instrument_profile.decay_beta_0 0.03
_instrument_profile.decay_beta_1 0
_instrument_profile.broad_gauss_sigma_0 {value['sigma_0']}
_instrument_profile.broad_gauss_sigma_1 {value['sigma_1']}
_instrument_profile.broad_gauss_sigma_2 {value['sigma_2']}
_instrument.setup_twotheta_bank {patterns.BANK}
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear {patterns.DIFC}
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
"""
    return _experiment(
        'time-of-flight', value, observations, instrument, '_data.time_of_flight', TIMES
    )


def _crystal_file(value, observations):
    rows = []
    observed, sigma = observations
    for i, (spacing, measured, su) in enumerate(
        zip(CRYSTAL, observed, sigma, strict=True), start=1
    ):
        h, k, index = _index(spacing)
        rows.append(f'{i} {h} {k} {index} {measured:.10g} {su:.10g}')
    listed = '\n'.join(rows)
    return f"""data_bank

_edi.schema_version 3

_experiment_type.sample_form "single crystal"
_experiment_type.beam_mode "constant wavelength"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_experiment_type.polarisation unpolarised

_scattering_source.neutron_scattering_length sears1992
_instrument.setup_wavelength 0.8

loop_
_linked_structure.structure_id
_linked_structure.scale
fe {value['scale']}

loop_
_refln.id
_refln.index_h
_refln.index_k
_refln.index_l
_refln.intensity_meas
_refln.intensity_meas_su
{listed}
"""


def _index(spacing):
    square = round((patterns.CELL / spacing) ** 2)
    limit = math.isqrt(square)
    return next(
        (h, k, index)
        for h in range(limit, -1, -1)
        for k in range(h, -1, -1)
        for index in range(k, -1, -1)
        if h * h + k * k + index * index == square
    )


def experiment_text(kind, value, observations):
    """Return the experiment file of an angle, time or crystal pattern with its start values."""
    files = {'angle': _angle_file, 'time': _time_file, 'crystal': _crystal_file}
    return files[kind](value, observations)


def iron_text(adp_iso):
    """Return the structure file of iron with the given B."""
    source = ROOT / 'tests/fixtures/projects/pd-neut-tof_fe_pseudo-voigt/project/structures/fe.edi'
    return source.read_text(encoding='utf-8').replace('1.71513', str(adp_iso))


def project_files(name):
    """Return the case's project files by their path, or none for an unknown name.

    With TWICE at its end the name gives the pattern two times, fitted independently, each with a
    structure of its own.
    """
    if name.endswith(TWICE):
        return _twice(project_files(name.removesuffix(TWICE)))
    case = CASES.get(name)
    if case is None:
        return {}
    texts = {
        'project.edi': f'_edi.schema_version 3\n\n_metadata.name {name}\n',
        'structures/fe.edi': iron_text(case.start['adp_iso']),
        'experiments/bank.edi': experiment_text(case.kind, case.start, case.observations()),
        'analysis/analysis.edi': '_edi.schema_version 3\n\n_fitting_mode.type single\n',
    }
    return {path: text.encode() for path, text in texts.items()}


def _twice(files):
    texts = {path: raw.decode() for path, raw in files.items()}
    bank, structure = texts['experiments/bank.edi'], texts['structures/fe.edi']
    second = bank.replace('data_bank', 'data_second', 1).replace('\nfe ', '\nother ', 1)
    texts['experiments/second.edi'] = second
    texts['structures/other.edi'] = structure.replace('data_fe', 'data_other', 1)
    settings = texts['analysis/analysis.edi']
    texts['analysis/analysis.edi'] = settings.replace('type single', 'type independent')
    return {path: text.encode() for path, text in texts.items()}
