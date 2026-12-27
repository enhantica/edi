"""The best fits of the patterns in correlated_pairs with a Gaussian width at every angle.

U, V and the other terms are fitted, and W follows them so that U tan^2(theta) + V tan(theta) + W
is 1e-7 at its lowest point between the first and the last measured angle. Standalone crysta
calculates each pattern and the simplex method of scipy looks for the lowest sum of squares, so no
part of Auto fit takes part. It gives TIED_SUMS of correlated_pairs, from any near start:

    python -m tests.fixtures.assistant_sequence.tied_widths PATTERN START...
"""

import math
import sys
from bisect import bisect_left

import numpy as np
from scipy.optimize import minimize

from tests.fixtures.assistant_sequence import correlated_pairs as pairs
from tests.fixtures.assistant_sequence.sequence_rule_projects import calculate

SMALLEST = 1e-7
TERMS = (
    '_instrument_profile.broad_gauss_u',
    '_instrument_profile.broad_gauss_v',
    '_instrument.calib_twotheta_offset',
    '_cell.length_a',
    '_instrument_profile.asym_fcj_sl',
)
STEPS = (0.01, 0.02, 0.002, 0.002, 0.01)


def constant_term(u, v, first, last):
    """Give the W for which the smallest variance between two tangents is SMALLEST."""
    points = [first, last]
    if u > 0 and first < -v / (2 * u) < last:
        points.append(-v / (2 * u))
    return SMALLEST - min(u * t * t + v * t for t in points)


def measured(files):
    text = files['experiments/echidna.edi'].decode().split('_data.intensity_meas_su\n', 1)[1]
    rows = text.split('\n_experiment_type', 1)[0].splitlines()
    return [tuple(float(row.split()[i]) for i in (0, 2, 3)) for row in rows if row.strip()]


def sum_of_squares(name, values):
    files = pairs.project_files(name)
    points = measured(files)
    offset = values[2] if len(values) > 2 else pairs.ZERO_SHIFT
    ends = [math.tan(math.radians((points[i][0] - offset) / 2)) for i in (0, -1)]
    terms = {tag: repr(float(value)) for tag, value in zip(TERMS, values, strict=False)}
    terms['_instrument_profile.broad_gauss_w'] = repr(constant_term(*values[:2], *ends))
    calculated = calculate(pairs._with_values(files, terms), 'experiments/echidna.edi')
    grid = sorted(calculated)

    def at(x):
        near = bisect_left(grid, x)
        return calculated[min(grid[max(0, near - 1) : near + 1], key=lambda angle: abs(angle - x))]

    return sum(((y - float(at(x))) / su) ** 2 for x, y, su in points)


def best_fit(name, start):
    steps = np.array(STEPS[: len(start)])
    corners = np.vstack([np.zeros(len(start)), np.eye(len(start))])
    fit = minimize(
        lambda moved: sum_of_squares(name, [float(v) for v in start + moved * steps]),
        np.zeros(len(start)),
        method='Nelder-Mead',
        options={'initial_simplex': corners, 'xatol': 1e-5, 'fatol': 1e-5, 'maxfev': 400},
    )
    return fit.fun, start + fit.x * steps


if __name__ == '__main__':
    print(best_fit(sys.argv[1], [float(value) for value in sys.argv[2:]]))
