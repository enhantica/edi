"""Backgrounds between given points, for the terms Auto fit holds and tries again at its end.

The calculated pattern is a straight line from point to point and no peak, so it is linear in
those intensities. Linear least squares gives every fit of some of them, without the program.
"""

import re
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from tests.fixtures.assistant_sequence.determined_terms import project_files as width_files
from tests.fixtures.c13_t6_background.project import materialize

SWAP_X = (40, 41, 42, 43, 52, 53, 54, 55, 56, 67, 68, 69, 70)
SWAP_Y = (99, 91.2, 79.4, 71.6, 1.2, 3.3, 1.4, 3.5, 1.6, 71.9, 79.6, 91.3, 99)
PAIR_X = (40, *(round(54.5 + i / 10, 1) for i in range(10)), 70)
PAIR_Y = (99, 13.3, 11.64, 13.98, 12.32, 14.66, 13, 15.34, 13.68, 16.02, 14.36, 101)
BOTH_X = (40, 40.1, 40.2, 49.9, 50, 50.1, 59.9, 60, 60.1, 69.8, 69.9, 70)
BOTH_Y = (99, 100, 98, 2, -1, 1, 1, -2, 2, 98, 100, 99)

# Each case: where the pattern is measured, its intensities (with an uncertainty of 1) and where
# the intensities of the background start.
CASES = {
    # Each of the two inner terms is uncertain while the other is free. The third is the clearer
    # one, but with the second held at -4 the pattern is fitted worse than with the third at -1.
    'swap': (SWAP_X, SWAP_Y, (90, -4, -1, 90)),
    # Measured only half way between the two inner points, so their correlation is above 0.99.
    'pair': (PAIR_X, PAIR_Y, (90, -32, 0, 90)),
    # Two inner terms measured apart from each other. Each is about zero within its uncertainty and
    # starts far from there.
    'both': (BOTH_X, BOTH_Y, (90, 12, 12, 90)),
    # The first, the first once more with its second term held where it belongs, and the pair.
    'three': (
        (*SWAP_X, *(x + 30 for x in SWAP_X), *(x + 60 for x in PAIR_X)),
        (*SWAP_Y, *SWAP_Y, *PAIR_Y),
        (90, -4, -1, 90, 1.5, -1, 90, -32, 0, 90),
    ),
}


# The cases with peaks: one or two of their profile terms are fitted.
WIDTHS = {'negative', 'just-negative', 'trapped-width', 'fitted-rise'}


def places(name):
    return [40 + 10 * i for i in range(len(CASES[name][2]))]


def term(number):
    """Return the name of a background intensity, counted from 1."""
    return f'experiment.background[{number}].intensity'


def best(name, held=()):
    """Fit all terms but those numbered in `held`, which stay at their start.

    Return values, uncertainties, sum of squares and correlations. The uncertainties carry the
    goodness of fit.
    """
    x, observed, start = CASES[name]
    columns = np.array([
        [np.interp(at, places(name), row) for row in np.eye(len(start))] for at in x
    ])
    values = np.array(start, dtype=float)
    kept = [number - 1 for number in held]
    free = [i for i in range(len(start)) if i not in kept]
    fixed = columns[:, kept] @ values[kept]
    values[free], *_ = np.linalg.lstsq(columns[:, free], np.array(observed) - fixed, rcond=None)
    left = np.array(observed) - columns @ values
    total = float(left @ left)
    spread = np.linalg.inv(columns[:, free].T @ columns[:, free])
    width = np.sqrt(np.diag(spread))
    uncertainties = np.zeros(len(start))
    uncertainties[free] = width * np.sqrt(total / (len(x) - len(free)))
    return values, uncertainties, total, spread / np.outer(width, width)


def two_datasets():
    """The LBCO pattern with a negative width twice, fitted together."""
    files = dict(width_files('negative'))
    bank = files['experiments/hrpt.edi']
    files['experiments/second.edi'] = bank.replace(b'data_hrpt', b'data_second', 1)
    analysis = re.sub(rb'_fitting_mode\.type \S+\n', b'', files['analysis/analysis.edi'])
    files['analysis/analysis.edi'] = analysis + b'\n_fitting_mode.type joint\n'
    return files


def project_files(name):
    """Return the case's project files by their path."""
    if name == 'two-negative':
        return two_datasets()
    if name not in CASES:
        return width_files(name) if name in WIDTHS else {}
    x, observed, start = CASES[name]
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
        points = ''.join(
            f'{at} {value}()\n' for at, value in zip(places(name), start, strict=True)
        )
        bank.write_text(text.replace(given, points), encoding='utf-8')
        return {
            path.relative_to(root).as_posix(): path.read_bytes() for path in root.rglob('*.edi')
        }
