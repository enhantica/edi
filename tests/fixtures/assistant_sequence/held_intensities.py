"""PbSO4 as a Pawley phase in a short range, with given intensities and peaks that start narrow.

The intensities, the cell and the observations are those of the shipped example. Only the points
from 26 to 34 degrees are kept, and of the intensities those of the reflections in that range. The
Gaussian width starts at a third of its published value, so a fit widens the peaks, and more
reflections outside the range then reach into it.
"""

import math
import re
from functools import cache

from tests.fixtures.assistant_sequence.sequence_rule_projects import source_files

CASE = 'pd-xray-cwl_pbso4-lab_pawley'
RANGE = (26.0, 34.0)
WAVELENGTH = 1.54056
CELL = (8.48071, 5.398951, 6.960507)
NARROW = '0.004'
FREED = '0 2 0'


def two_theta(indices):
    inverse_d = math.hypot(*(int(i) / edge for i, edge in zip(indices, CELL, strict=True)))
    return 2 * math.degrees(math.asin(WAVELENGTH / 2 * inverse_d))


def setting(line, reach, freed):
    """One line of the settings without its uncertainty, or nothing for a reflection left out."""
    words = line.split()
    if len(words) == 5 and words[0] == 'pbso4':
        if not reach[0] <= two_theta(words[1:4]) <= reach[1]:
            return None
        mark = '()' if ' '.join(words[1:4]) in freed else ''
        return f'{" ".join(words[:4])} {words[4].partition("(")[0]}{mark}'
    if len(words) == 2 and words[0] == 'pbso4':
        return f'{line}()'
    return re.sub(r'\(\d+\)$', '', line)


def bank(text, name, *, width, reach, freed=()):
    header, points = text.split('_data.intensity_meas_su\n', 1)
    lines = [setting(line, reach, freed) for line in header.splitlines()]
    header = '\n'.join(line for line in lines if line is not None).replace(
        'data_lab', f'data_{name}', 1
    )
    header = re.sub(r'(broad_gauss_w) \S+', rf'\1 {width}()', header)
    kept = [
        point
        for point in points.splitlines()
        if point.strip() and RANGE[0] <= float(point.split()[0]) <= RANGE[1]
    ]
    return (f'{header}\n_data.intensity_meas_su\n' + '\n'.join(kept) + '\n').encode()


@cache
def project_files(variant):
    settings = {
        'held': {'width': NARROW, 'reach': RANGE},
        'one-free': {'width': NARROW, 'reach': RANGE, 'freed': (FREED,)},
        'joint': {'width': NARROW, 'reach': RANGE},
    }.get(variant)
    if settings is None:
        return {}
    files = source_files(CASE)
    phase = 'structures/pbso4.edi'
    files[phase] = re.sub(rb'\(\d+\)', b'', files[phase])
    text = files.pop('experiments/lab.edi').decode()
    names = ('first', 'second') if variant == 'joint' else ('lab',)
    for name in names:
        files[f'experiments/{name}.edi'] = bank(text, name, **settings)
    if variant == 'joint':
        files['analysis/analysis.edi'] = (
            b'_edi.schema_version 3\n_fitting_mode.type joint\n'
            b'\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\nfirst 0.5\nsecond 0.5\n'
        )
    return files
