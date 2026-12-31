# SPDX-License-Identifier: BSD-3-Clause
"""Author the three LaB6 witnesses with the standalone Crysta calculator."""

import math
from bisect import bisect_left
from pathlib import Path

from tests.fixtures.assistant_sequence import correlated_pairs as pairs
from tests.fixtures.assistant_sequence.sequence_rule_projects import calculate

EXPERIMENT = 'experiments/echidna.edi'
STRUCTURE = 'structures/lab6.edi'
SECOND_PHASE = 'structures/lab6_other.edi'
CASE = 'new-at-limit'


def measured_points(angles, reference):
    grid = sorted(reference)
    observed = []
    for index, angle in enumerate(angles):
        x = float(angle)
        near = bisect_left(grid, x)
        at = min(grid[max(0, near - 1) : near + 1], key=lambda point: abs(point - x))
        assert abs(at - x) < 0.002, f'The standalone calculator supplies {x} degrees'
        y = float(reference[at])
        su = math.sqrt(y)
        observed.append((angle, f'{y + 0.15 * su * math.sin(index):.6f}', f'{su:.4f}'))
    return observed


def measured_fixture(*, minimum, two_phases=False):
    encode, angles = pairs._pattern_files(CASE)
    inputs = encode([(angle, 1, 1) for angle in angles])
    if two_phases:
        inputs[SECOND_PHASE] = (
            inputs[STRUCTURE]
            .replace(b'data_lab6', b'data_lab6_other', 1)
            .replace(b'4.156885', b'4.1655')
        )
        inputs[EXPERIMENT] = inputs[EXPERIMENT].replace(
            b'lab6 42.98374\n', b'lab6 42.98374\nlab6_other 24\n'
        )
    # U(tan(theta) - 1.2)^2 + minimum, at the same reflections as correlated_pairs.
    truth = {
        '_instrument_profile.broad_gauss_u': '0.2',
        '_instrument_profile.broad_gauss_v': '-0.48',
        '_instrument_profile.broad_gauss_w': repr(0.2 * 1.2**2 + minimum),
        '_instrument_profile.broad_lorentz_y': '0.1',
        '_instrument_profile.asym_fcj_sl': '0',
        '_instrument_profile.asym_fcj_dl': '0',
    }
    reference = calculate(pairs._with_values(inputs, truth), EXPERIMENT)
    observed = measured_points(angles, reference)
    measured = encode(observed)[EXPERIMENT]
    if two_phases:
        measured = measured.replace(b'lab6 42.98374\n', b'lab6 42.98374\nlab6_other 24\n')
    start = dict(truth)
    if two_phases:
        start['_instrument_profile.broad_lorentz_y'] = '0.15'
    else:
        width = '_instrument_profile.broad_gauss_w'
        start[width] = repr(1.05 * float(truth[width]))
    result = pairs._with_values({EXPERIMENT: measured}, start)[EXPERIMENT]
    if two_phases:
        return result.replace(b'data_echidna', b'data_mixed', 1), inputs[SECOND_PHASE]
    return result.replace(b'data_echidna', b'data_centre', 1)


def write(root):
    root.mkdir(exist_ok=True, parents=True)
    (root / 'edge.edi').write_bytes(
        pairs.project_files(CASE)[EXPERIMENT].replace(b'data_echidna', b'data_edge', 1)
    )
    (root / 'centre.edi').write_bytes(measured_fixture(minimum=0.05))
    mixed, phase = measured_fixture(minimum=1e-4, two_phases=True)
    (root / 'mixed.edi').write_bytes(mixed)
    (root / 'lab6_other.edi').write_bytes(phase)


if __name__ == '__main__':
    write(Path(__file__).parent)
