"""Projects with a known cell, where another term moves the peaks almost as the cell does.

A slower rise of the pulse moves every peak to longer times, nearly in proportion to its d spacing,
and over a short range of angles so does an offset of the detector. Both patterns come from the
textbook formulas in tests/fixtures/auto_fit_rule/patterns.py.
"""

import functools
import statistics
from dataclasses import dataclass, field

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
    seed: int
    # What a fit of the pattern can tell, without anything that is not in it.
    free: tuple = field(default=())

    def calculate(self, **values):
        if self.kind == 'time':
            return pulsed.calculate(**values)
        return groups.calculate(ANGLES, **values)

    def observations(self):
        pure = self.calculate(**self.truth)
        sigma = np.sqrt(pure)
        return pure + sigma * _noise(len(pure), self.seed), sigma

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
TOGETHER = ('offset', 'rise_0', 'rise_1')
ANGLE = groups.TRUTH | {'zero': 0.0}
ANGLE_START = ANGLE | groups.NEAR
ANGLE_FREE = ('scale', 'a', 'c', 'z', 'adp_iso', 'zero', 'level', 'slope', 'w', 'x')
# From this on a cell counts as blurred by the terms of the profile.
LESS_CERTAIN = 3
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


@functools.cache
def best(name, *held):
    """Return the best fit of the pattern with the named terms at their start values."""
    case = CASES[name]
    return case.best(**{term: case.start[term] for term in held})


def profile_of(name):
    """Return the terms of the profile and the offset the pattern's formula has."""
    return tuple(term for term in CASES[name].free if term.startswith(PROFILE))


def blurring(name, *held):
    """Return how many times less certain the fitted terms of the profile make `a`, and which.

    `held` are at their start values. The others count as known in turn: first the one that takes
    most of the uncertainty away, then the next, until the cell is no more than three times as
    uncertain as with all of them known.
    """
    case = CASES[name]
    fixed = case.truth | {term: case.start[term] for term in held}
    values, _, _ = best(name, *held)
    _, sigma = case.observations()
    slopes = {}
    for term, value in values.items():
        step = 1e-5 * max(abs(value), 1e-2)
        above, below = (
            case.calculate(**fixed | values | {term: value + move}) for move in (step, -step)
        )
        slopes[term] = (above - below) / (2 * step) / sigma

    def uncertainty(known):
        free = [term for term in slopes if term not in known]
        columns = np.array([slopes[term] for term in free])
        return np.sqrt(np.linalg.inv(columns @ columns.T)[free.index('a'), free.index('a')])

    asked = [term for term in profile_of(name) if term not in held]
    surest = uncertainty(asked)
    found = []
    while uncertainty(found) > LESS_CERTAIN * surest:
        rest = [term for term in asked if term not in found]
        found.append(min(rest, key=lambda term: uncertainty([*found, term])))
    return uncertainty([]) / surest, found


def paths(name):
    return TIME_PATHS if CASES[name].kind == 'time' else groups.PATHS


def project_files(name):
    """Return the project's files by their path; nothing in them is marked free."""
    case = CASES[name]
    if case.kind == 'time':
        return pulsed.project_files(start=case.start, measured=case.observations())
    return groups.files_of(_Measured(start=case.start, angles=ANGLES, source=case), name)


@dataclass(frozen=True)
class _Measured(groups.Case):
    """A project of the groups with the pattern of another case."""

    source: Case | None = None

    def observations(self):
        return self.source.observations()
