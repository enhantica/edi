"""Projects with a known cell, where another term moves the peaks almost as the cell does.

A slower rise of the pulse moves every peak to longer times, nearly in proportion to its d spacing,
and over a short range of angles so does an offset of the detector. Both patterns come from the
textbook formulas in tests/fixtures/auto_fit_rule/patterns.py.
"""

import functools
import statistics
from dataclasses import dataclass, field, replace

import numpy as np

from tests.fixtures.auto_fit_groups import projects as groups
from tests.fixtures.auto_fit_groups import pulsed
from tests.fixtures.auto_fit_rule import patterns

PROFILE = ('rise', 'decay', 'sigma', 'offset', 'zero', 'w', 'x')
ANGLES = np.round(np.arange(15, 50.01, 0.1), 4)
TIME_PATHS = pulsed.PULSE | {
    'a': 'structure.cell.length_a',
    'offset': 'experiment.instrument.calib_d_to_tof_offset',
    **{f'sigma_{n}': f'{pulsed.PROFILE}broad_gauss_sigma_{n}' for n in range(3)},
}


def _noise(points, seed):
    """Return normally distributed numbers, the same ones on every machine."""
    return np.array(statistics.NormalDist().samples(points, seed=seed))


@dataclass(frozen=True)
class Case:
    """One pattern: what is true, what the project starts from, and the term beside the cell."""

    kind: str
    truth: dict
    start: dict
    term: str
    seed: int | None
    # What a fit of the pattern can tell, without anything that is not in it.
    free: tuple = field(default=())
    angles: np.ndarray = field(default_factory=lambda: ANGLES, repr=False, compare=False)

    def calculate(self, **values):
        if self.kind == 'special':
            return _with_one_shift(**values)
        if self.kind == 'time':
            return pulsed.calculate(**values)
        return groups.calculate(self.angles, **values)

    def observations(self):
        pure = self.calculate(**self.truth)
        sigma = np.sqrt(pure)
        noise = (
            np.where(np.arange(len(pure)) % 2, -1.0, 1.0)
            if self.seed is None
            else _noise(len(pure), self.seed)
        )
        return pure + sigma * noise, sigma

    def best(self, **held):
        """Fit the free terms but the held ones; return values, uncertainties and sum."""
        fixed = self.truth | held

        def model(**values):
            return self.calculate(**fixed | values)

        begin = {name: self.truth[name] for name in self.free if name not in held}
        return patterns.least_squares(model, begin, *self.observations())


PULSE = pulsed.TRUTH | {'rise_0': 0.0, 'rise_1': 0.3}
PULSE_START = pulsed.START | {'rise_0': 0.0, 'rise_1': 0.3}
PULSE_FREE = tuple(name for name in PULSE if name != 'rise_0')
SLOW = pulsed.TRUTH | {'rise_0': 0.05, 'rise_1': 0.07}
SLOW_START = {name: pulsed.START[name] for name in ('scale', 'a', 'adp_iso', 'level')}
ANGLE = groups.TRUTH | {'zero': 0.0}
ANGLE_START = ANGLE | groups.NEAR
ANGLE_FREE = ('scale', 'a', 'c', 'z', 'adp_iso', 'zero', 'level', 'slope', 'w', 'x')
CASES = {
    # The rise is that of the instrument file. The pattern tells it to a fifth, and as long as it
    # is fitted the cell is four times less certain.
    'rise-known': Case('time', PULSE, PULSE_START, 'rise_1', 3, PULSE_FREE),
    # The same with peaks twice as wide at the start as they are.
    'rise-known-wide': Case(
        'time',
        PULSE,
        PULSE_START | {f'sigma_{n}': 4 * PULSE[f'sigma_{n}'] for n in range(3)},
        'rise_1',
        3,
        PULSE_FREE,
    ),
    # A faster rise, which the pattern does not tell at all.
    'rise-untold': Case(
        'time', PULSE | {'rise_1': 0.6}, PULSE_START | {'rise_1': 0.6}, 'rise_1', 3, PULSE_FREE
    ),
    # The rise is twice that of the instrument file, and the pattern shows it.
    'rise-other': Case('time', PULSE, PULSE_START | {'rise_1': 0.15}, 'rise_1', 3, PULSE_FREE),
    # The rise is a third of that of the instrument file. The wrong one costs less than 2 percent,
    # and the cell takes it over.
    'rise-lower': Case(
        'time', PULSE | {'rise_1': 0.2}, PULSE_START | {'rise_1': 0.6}, 'rise_1', 3, PULSE_FREE
    ),
    # A slower pulse. The offset and the two terms of the rise each leave the cell certain. Fitted
    # together they do not. All start at the values of the instrument, which are the true ones.
    'only-together': Case('time', SLOW, SLOW | SLOW_START, '', 3, tuple(SLOW)),
    # No offset was put in. The noise takes the best fit two uncertainties away from that, one
    # pattern to each side, and the cell with it.
    'offset-below': Case('angle', ANGLE, ANGLE_START, 'zero', 7, ANGLE_FREE),
    'offset-above': Case('angle', ANGLE, ANGLE_START, 'zero', 24, ANGLE_FREE),
}


OFFSET_CASES = {
    'angle-weak': Case(
        'angle',
        groups.TRUTH | {'zero': 0.0003},
        groups.TRUTH | {'zero': 0.0},
        'zero',
        None,
        ('zero',),
        groups.ANGLES,
    ),
    'time-weak': Case(
        'time',
        pulsed.TRUTH | {'offset': 0.04},
        pulsed.TRUTH | {'offset': 0.0},
        'offset',
        None,
        ('offset',),
    ),
    'angle-fixed': Case(
        'angle',
        groups.TRUTH | {'zero': 0.001},
        groups.TRUTH | {'zero': 0.001, 'scale': 28.0},
        'zero',
        None,
        ('scale',),
        groups.ANGLES,
    ),
    'angle-correlated': Case(
        'angle',
        groups.TRUTH | {'zero': 0.01},
        groups.TRUTH | {'zero': 0.0},
        'zero',
        None,
        ('a', 'zero'),
        groups.ONE_PEAK,
    ),
    'angle-not-ended': Case(
        'angle',
        groups.TRUTH | {'zero': 0.01},
        groups.TRUTH | {'zero': 2.0},
        'zero',
        None,
        ('zero',),
        groups.ANGLES,
    ),
    'angle-weak-shape': Case(
        'angle',
        groups.TRUTH | {'zero': 0.0007, 'x': 0.0003},
        groups.TRUTH | {'zero': 0.0, 'x': 0.0},
        'x',
        None,
        ('zero', 'x'),
        groups.ANGLES,
    ),
    'angle-no-bragg': Case(
        'angle',
        groups.TRUTH | {'zero': 0.0, 'scale': 0.0, 'slope': 0.0},
        groups.TRUTH | {'zero': 0.0, 'scale': 0.0, 'slope': 0.0, 'level': 18.0},
        'zero',
        None,
        ('level',),
        groups.ANGLES,
    ),
    'time-special-shift': Case(
        'special',
        pulsed.TRUTH | {'offset': 0.0, 'shift': 0.05},
        pulsed.TRUTH | {'offset': 0.0, 'shift': 0.0, 'level': 18.0},
        'shift',
        None,
        ('shift', 'level'),
    ),
}
PROJECTS = CASES | OFFSET_CASES
JOINT_GOOD = replace(
    OFFSET_CASES['angle-weak'],
    truth=groups.TRUTH | {'zero': 0.02},
    start=groups.TRUTH | {'zero': 0.0, 'adp_iso': 0.55},
    free=('zero', 'adp_iso'),
)
SPECIAL_ROW = b"""
loop_
_special_reflection.structure_id
_special_reflection.index_h
_special_reflection.index_k
_special_reflection.index_l
_special_reflection.calib_d_to_tof_offset
fe 1 1 0 0
"""


def _with_one_shift(*, shift, **values):
    """Shift the (110) family of body-centred iron by changing just its arrival time."""
    spacing = values['a'] / 2**0.5
    peak = [(spacing, 12 * patterns.intensity(spacing, values['adp_iso']))]
    profile = {
        'scale': values['scale'],
        'rise': (values['rise_0'], values['rise_1']),
        'decay': (values['decay_0'], values['decay_1']),
        'sigma': (values['sigma_0'], values['sigma_1'], values['sigma_2']),
    }
    original = patterns.time_of_flight(pulsed.TIMES, peak, **profile)
    shifted = patterns.time_of_flight(pulsed.TIMES - shift, peak, **profile)
    return pulsed.calculate(**values) - original + shifted


def _joint_files(name):
    good = JOINT_GOOD
    if name == 'joint-offset-rejected':
        # A coarser grid is enough to observe the trade-off in these two banks.
        good = replace(good, angles=good.angles[::4])
    files = _angle_files(good, name)
    ready = files.pop('experiments/bank.edi')
    files['experiments/good.edi'] = ready.replace(b'data_bank', b'data_good', 1)
    other = OFFSET_CASES['angle-not-ended']
    if name == 'joint-convergent':
        other = replace(other, start=other.start | {'zero': 0.0})
    elif name == 'joint-offset-rejected':
        other = replace(other, angles=other.angles[other.angles <= 90])
    _add_angle_bank(files, other, 'troubled', 'bad_fe')
    files['analysis/analysis.edi'] = (
        b'_edi.schema_version 3\n\n_fitting_mode.type joint\n\n'
        b'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\ngood 0.5\ntroubled 0.5\n'
    )
    if name == 'joint-offset-rejected':
        reference = replace(good, truth=good.truth | {'zero': 0.0})
        _add_angle_bank(files, reference, 'reference', 'fe')
        files['analysis/analysis.edi'] = (
            b'_edi.schema_version 3\n\n_fitting_mode.type joint\n\n'
            b'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\n'
            b'good 0.5\nreference 0.25\ntroubled 0.25\n\n'
            b'loop_\n_alias.id\n_alias.parameter_unique_name\n'
            b'good_zero good.instrument.calib_twotheta_offset\n'
            b'reference_zero reference.instrument.calib_twotheta_offset\n\n'
            b'loop_\n_constraint.id\n_constraint.expression\n'
            b'shared_offset "reference_zero = good_zero"\n'
        )
    return files


def _add_angle_bank(files, case, bank, phase):
    standalone = _angle_files(case, bank)
    header = standalone['experiments/bank.edi'].replace(b'data_bank', f'data_{bank}'.encode(), 1)
    files[f'experiments/{bank}.edi'] = header.replace(b'fe ', f'{phase} '.encode())
    if phase != 'fe':
        files[f'structures/{phase}.edi'] = standalone['structures/fe.edi'].replace(
            b'data_fe', f'data_{phase}'.encode(), 1
        )


def _two_correlated_banks():
    # Holding alpha at its true zero costs nothing. Beta has a larger shift and pays for a hold.
    case = OFFSET_CASES['angle-correlated']
    first = replace(case, truth=case.truth | {'zero': 0.0})
    second = replace(
        case, truth=case.truth | {'zero': 0.15}, angles=np.round(np.arange(33, 40.01, 0.05), 4)
    )
    files = _angle_files(first, 'joint-correlation-holds')
    del files['experiments/bank.edi']
    _add_angle_bank(files, first, 'alpha', 'fe')
    _add_angle_bank(files, second, 'beta', 'beta_fe')
    files['analysis/analysis.edi'] = (
        b'_edi.schema_version 3\n\n_fitting_mode.type joint\n\n'
        b'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\nalpha 0.5\nbeta 0.5\n'
    )
    return files


@functools.cache
def best(name, *held):
    """Return the best fit of the pattern with the named terms at their start values."""
    case = CASES[name]
    return case.best(**{term: case.start[term] for term in held})


def profile_of(name):
    """Return the terms of the profile and the offset the pattern's formula has."""
    return tuple(term for term in CASES[name].free if term.startswith(PROFILE))


def paths(name):
    return TIME_PATHS if PROJECTS[name].kind == 'time' else groups.PATHS


def project_files(name):
    """Return the project's files by their path; nothing in them is marked free."""
    if name in {'joint-offset-retry', 'joint-convergent', 'joint-offset-rejected'}:
        return _joint_files(name)
    if name == 'joint-correlation-holds':
        return _two_correlated_banks()
    case = PROJECTS[name]
    if case.kind == 'angle':
        return _angle_files(case, name)
    files = pulsed.project_files(start=case.start, measured=case.observations())
    if case.kind == 'special':
        files['experiments/bank.edi'] += SPECIAL_ROW
    return files


def _angle_files(case, name):
    return groups.files_of(_Measured(start=case.start, angles=case.angles, source=case), name)


@dataclass(frozen=True)
class _Measured(groups.Case):
    """A project of the groups with the pattern of another case."""

    source: Case | None = None

    def observations(self):
        return self.source.observations()
