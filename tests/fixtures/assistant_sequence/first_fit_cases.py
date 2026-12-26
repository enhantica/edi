# SPDX-License-Identifier: BSD-3-Clause
"""Backgrounds between given points, for the terms the first fit of Auto fit holds or keeps.

The calculated pattern is a straight line from point to point and no peak, so linear least squares
gives every fit of some of the intensities, without the program. Each case has two clear outer
points and two uncertain inner ones, at 50 and 60 degrees. The errors go up and down in turn, in
groups that leave the best fit where it was put.
"""

from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from tests.fixtures.c13_t6_background.project import materialize

PLACES = (40, 50, 60, 70)
OUTER = 90.0


def _group(at, value, error, repeats=1):
    """Return points close to `at` that are off by `error`: up, down, down, up."""
    signs = np.tile([1, -1, -1, 1], repeats)
    places = at + 0.01 * np.arange(len(signs))
    return list(zip(places, value + error * signs, strict=True))


def _between(low, high, error, reach=1.0):
    """Return points half way between the inner two, on a line from `low` to `high`."""
    places = np.linspace(55 - reach, 55 + reach, 8)
    signs = np.tile([1, -1, -1, 1], 2)
    return list(zip(places, low + (high - low) * (places - 50) / 10 + error * signs, strict=True))


def _ends(error):
    return [*_group(40, OUTER, error, 2), *_group(69.93, OUTER, error, 2)]


# Each case: the measured points with an uncertainty of 1, and where the intensities start.
CASES = {
    # Both inner terms are within two uncertainties of zero. The one at 60 is the less determined,
    # the one at 50 the smaller, and it starts far from its best value.
    'order': (
        [*_ends(1), *_group(50, -0.4, 1, 4), *_group(60, 0.5, 1)],
        (OUTER, 12, 1, OUTER),
    ),
    # One uncertain term, which starts far from its best value.
    'told': ([*_ends(1), *_group(50, 20, 1), *_group(60, 0.4, 1)], (OUTER, 20, 12, OUTER)),
    # Each inner term is uncertain while the other is free. With the one at 60 held at its start
    # the one at 50 is clear, and close to its start.
    'cleared': ([*_ends(1), *_between(4.5, 5.5, 1)], (OUTER, 10, 0, OUTER)),
    # Both inner terms are clear and correlated above 0.99, since their points lie so close
    # together. Holding one of them at its start or at zero spoils the slope of those points.
    'pair-needed': ([*_ends(1), *_between(150, 50, 1, 0.5)], (OUTER, 100, 100, OUTER)),
    # The same pair, but the start has the slope right.
    'pair-spare': ([*_ends(1), *_between(100, 100, 1, 0.5)], (OUTER, 102, 99, OUTER)),
}


def term(number):
    """Return the name of a background intensity, counted from 1."""
    return f'experiment.background[{number}].intensity'


def best(name, held=()):
    """Fit all terms but those numbered in `held`, which stay at their start.

    Return the values, their uncertainties with the goodness of fit, the sum of squares and the
    reduced chi-square.
    """
    points, start = CASES[name]
    x, observed = np.array(sorted(points)).T
    columns = np.array([np.interp(x, PLACES, row) for row in np.eye(len(start))]).T
    values = np.array(start, dtype=float)
    free = [i for i in range(len(start)) if i + 1 not in held]
    kept = [number - 1 for number in held]
    left = observed - columns[:, kept] @ values[kept]
    values[free], *_ = np.linalg.lstsq(columns[:, free], left, rcond=None)
    total = float(((observed - columns @ values) ** 2).sum())
    reduced = total / (len(x) - len(free))
    uncertainties = np.zeros(len(start))
    spread = np.linalg.inv(columns[:, free].T @ columns[:, free])
    uncertainties[free] = np.sqrt(np.diag(spread) * reduced)
    return values, uncertainties, total, reduced


def correlation(name):
    """Return the correlation of the two inner terms with all four free."""
    x = np.array(sorted(CASES[name][0]))[:, 0]
    columns = np.array([np.interp(x, PLACES, row) for row in np.eye(len(PLACES))]).T
    spread = np.linalg.inv(columns.T @ columns)
    return float(spread[1, 2] / np.sqrt(spread[1, 1] * spread[2, 2]))


def start_sum(name):
    """Return the number of points and the sum of squares where the project starts."""
    points, start = CASES[name]
    x, observed = np.array(sorted(points)).T
    return len(x), float(((observed - np.interp(x, PLACES, start)) ** 2).sum())


def project_files(name):
    """Return the case's project files by their path, every intensity marked free."""
    points, start = CASES[name]
    x, observed = zip(*sorted(points), strict=True)
    with TemporaryDirectory() as folder:
        root = materialize(
            Path(folder) / name,
            {'project': 'pd-neut-cwl-linear', 'type': 'line-segment'},
            x,
            observed,
        )
        bank = root / 'experiments/experiment.edi'
        text = bank.read_text(encoding='utf-8')
        given = f'{x[0]:.17g} 10\n{x[-1]:.17g} 35\n'
        assert text.count(given) == 1, 'The two outer points are written once'
        rows = ''.join(f'{at} {value}()\n' for at, value in zip(PLACES, start, strict=True))
        bank.write_text(text.replace(given, rows), encoding='utf-8')
        return {
            path.relative_to(root).as_posix(): path.read_bytes() for path in root.rglob('*.edi')
        }
