"""LaB6 powder patterns whose fit can hardly tell two or three parameters apart.

Each pattern holds the points around a few reflections, calculated by standalone crysta. The
Gaussian variance U tan^2(theta) + V tan(theta) + W has its lowest point near one of them. A fixed
Lorentzian width slightly above the true one then presses the Gaussian width there against zero,
which is a limit of the model.
"""

import math
import re
from bisect import bisect_left
from functools import cache

from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    FCJ,
    calculate,
    source_files,
    write_files,
)
from tests.fixtures.example_text import replaced

PROFILE = 'experiment.instrument_profile.'
WIDTHS = [PROFILE + f'broad_gauss_{term}' for term in 'uvw']
APERTURE = PROFILE + 'asym_fcj_sl'
ZERO, CELL = 'experiment.instrument.calib_twotheta_offset', 'structure.cell.length_a'

WAVELENGTH, CELL_LENGTH, ZERO_SHIFT = 1.623899, 4.156885, -0.45778
APERTURE_START = 0.045
GAUSS_U = 0.2
LORENTZ_Y = 0.10
_EXPERIMENT, _STRUCTURE = 'experiments/echidna.edi', 'structures/lab6.edi'

# h^2 + k^2 + l^2 of the reflections, tan(theta) of the lowest Gaussian variance, that variance,
# the fixed Lorentzian width of the fit, and the aperture.
_PATTERNS = {
    'data': ((11, 12, 14, 16, 25), 1.25, 0.05, LORENTZ_Y, 0.05),
    'data-at-limit': ((11, 12, 14, 16, 25), 1.25, 1e-4, 0.103, 0.05),
    'new-at-limit': ((5, 9, 12, 16, 20, 25), 1.2, 1e-4, 0.15, 0.0),
    'again-at-limit': ((9, 12, 14, 16), 1.25, 1e-4, 0.103, 0.0),
    'loose-at-limit': ((8, 12, 14, 16), 1.25, 1e-4, 0.12, 0.0),
}
# The lowest weighted sum of squares with a Gaussian width above zero at every angle, and the terms
# that fit ends at: U, V, and in the last pattern the zero shift, the cell length and the aperture.
# From tied_widths.py, a fit without Auto fit.
TIED_SUMS = {
    'new-at-limit': 5254.0984,  # 0.1083255, -0.2535575
    'again-at-limit': 19.240448,  # 0.1993152, -0.4952211
    'loose-at-limit': 491.62202,  # 0.1110062, -0.2769301
    'data-at-limit': 6.9121874,  # 0.1993093, -0.4948595, -0.4627502, 4.1566952, 0.0644744
}
_WIDTHS_ONLY = {'new-at-limit', 'again-at-limit', 'loose-at-limit'}


def tangents(name):
    """Give tan(theta) of the reflections in a pattern."""
    sines = (WAVELENGTH * math.sqrt(n) / 2 / CELL_LENGTH for n in _PATTERNS[name][0])
    return [math.tan(math.asin(sine)) for sine in sines]


def smallest_variance(name, profile):
    """Give the smallest Gaussian variance among the reflections, relative to its W term."""
    u, v, w = (getattr(profile, f'broad_gauss_{term}').value for term in 'uvw')
    return min(u * t * t + v * t + w for t in tangents(name)) / w


def _with_values(files, values):
    files = dict(files)
    for tag, value in values.items():
        path = _STRUCTURE if tag == '_cell.length_a' else _EXPERIMENT
        text, found = re.subn(
            rf'(?m)^{re.escape(tag)} \S+$', f'{tag} {value}', files[path].decode()
        )
        assert found == 1, f'The LaB6 example states {tag} once'
        files[path] = text.encode()
    return files


def _pattern_files(name):
    """Give the example with a flat background, a function that sets its points, and its angles."""
    files = source_files(FCJ)
    header, data = files[_EXPERIMENT].decode().split('_data.intensity_meas_su\n', 1)
    data, tag, tail = data.partition('\n_experiment_type.sample_form')
    # The example's background table has thousands of knots, and every calculation reads them all.
    before, table = header.split('_background.intensity\n', 1)
    header = f'{before}_background.intensity\n1 0 200\n2 180 200\n\n{table.split("\n\n", 1)[1]}'
    header = replaced(header, 'lab6 42.98374()', 'lab6 42.98374')
    centres = [2 * math.degrees(math.atan(t)) + ZERO_SHIFT for t in tangents(name)]
    angles = [line.split()[0] for line in data.splitlines() if line.strip()]
    angles = [x for x in angles if any(abs(float(x) - centre) <= 0.8 for centre in centres)][::2]

    def encode(points):
        rows = [f'{x} {i} {value} {su}' for i, (x, value, su) in enumerate(points, start=1)]
        text = f'{header}_data.intensity_meas_su\n' + '\n'.join(rows) + tag + tail
        return {**files, _EXPERIMENT: text.encode()}

    return encode, angles


@cache
def project_files(name):
    if name not in _PATTERNS:
        return {}
    _, lowest, variance, lorentz_y, aperture = _PATTERNS[name]
    encode, angles = _pattern_files(name)
    gauss = {'u': GAUSS_U, 'v': -2 * GAUSS_U * lowest, 'w': GAUSS_U * lowest**2 + variance}
    truth = {f'_instrument_profile.broad_gauss_{term}': f'{gauss[term]:.6f}' for term in gauss}
    truth['_instrument_profile.broad_lorentz_y'] = LORENTZ_Y
    truth['_instrument_profile.asym_fcj_sl'] = truth['_instrument_profile.asym_fcj_dl'] = aperture
    calculated = calculate(_with_values(encode([(x, 1, 1) for x in angles]), truth), _EXPERIMENT)
    grid = sorted(calculated)

    def intensity(x):
        near = bisect_left(grid, float(x))
        point = min(grid[max(0, near - 1) : near + 1], key=lambda angle: abs(angle - float(x)))
        assert abs(point - float(x)) < 0.002, f'The solver calculated the point at {x} degrees'
        return float(calculated[point])

    measured = [(x, f'{intensity(x):.6f}', f'{intensity(x) ** 0.5:.4f}') for x in angles]
    start = {**truth, '_instrument_profile.broad_lorentz_y': lorentz_y}
    if name in _WIDTHS_ONLY:
        first = {'u': '0()', 'v': '0()', 'w': '0.1()'}
    else:
        away = {'u': 1.05, 'v': 1, 'w': 1.1}
        first = {term: f'{gauss[term] * away[term]:.4f}()' for term in gauss}
        start |= {
            '_instrument_profile.asym_fcj_sl': f'{APERTURE_START}()',
            '_instrument_profile.asym_fcj_dl': '0.0()',
            '_instrument.calib_twotheta_offset': '-0.457()',
            '_cell.length_a': '4.1569()',
        }
    start |= {f'_instrument_profile.broad_gauss_{term}': value for term, value in first.items()}
    return _with_values(encode(measured), start)


def correlated_pattern(folder, name):
    """Write a pattern as a project and give its folder."""
    write_files(folder / name, project_files(name))
    return folder / name
