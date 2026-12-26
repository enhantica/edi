"""Silicon time-of-flight projects whose fitted peak width is no number in an excluded region.

The peaks have the variance sigma_1 d^2 + sigma_0 with a negative sigma_0, so there is no width
below d = sqrt(-sigma_0 / sigma_1). The observations are what crysta calculates for such peaks from
8000 us up; everything below is excluded. The displacement of Si starts far too small, and while it
is fitted together with the widths, sigma_0 runs so low that the excluded peaks have no width.
"""

import re
from functools import cache

from tests.fixtures.assistant_sequence.sequence_rule_projects import calculate, source_files

CASE = 'pd-neut-tof_si-sepd'
STRUCTURE = 'structures/si.edi'
FIRST_USED, LAST_USED = 8000.0, 24000.0
FIRST_EXCLUDED = 5800.0
BACKGROUND = 120
NO_WIDTH_BELOW = (-28, 40)
ALWAYS_A_WIDTH = (3, 30)
RATES = {
    'rise_alpha_1': 0.6,
    'decay_beta_0': 0.04,
    'decay_beta_1': 0.01,
    'broad_lorentz_gamma_1': 0,
}
DISPLACEMENT = 2.0
STARTING_DISPLACEMENT = 0.2
# The displacement and the widths (sigma_0, sigma_1) in the pattern of each bank.
VARIANTS = {
    'one-bank': {'sepd': (DISPLACEMENT, NO_WIDTH_BELOW)},
    'two-displacements': {
        'first': (DISPLACEMENT, NO_WIDTH_BELOW),
        'second': (STARTING_DISPLACEMENT, ALWAYS_A_WIDTH),
    },
}


def with_widths(header, widths):
    names = ('broad_gauss_sigma_0', 'broad_gauss_sigma_1')
    return settings(header, dict(zip(names, widths, strict=True)))


def settings(header, values):
    for name, value in values.items():
        header = re.sub(rf'(_instrument_profile\.{name}) \S+', rf'\1 {value}', header)
    return header


def structure(text, displacement):
    return text.replace('0.5() Biso', f'{displacement} Biso').replace('()', '').encode()


def table(rows):
    return '_data.intensity_meas_su\n' + '\n'.join(' '.join(row) for row in rows) + '\n'


def observed(header, positions, phase, widths):
    """What crysta calculates, one standard deviation higher and lower in turn."""
    path = 'experiments/sepd.edi'
    used = [[position, '100', '10'] for position in positions if float(position) >= FIRST_USED]
    files = source_files(CASE) | {
        STRUCTURE: phase,
        path: (with_widths(header, widths) + table(used)).encode(),
    }
    calculated = calculate(files, path)
    rows = []
    for index, position in enumerate(positions):
        value = float(calculated.get(float(position), BACKGROUND))
        error = value**0.5
        rows.append([position, f'{value + error * (-1) ** index:.8g}', f'{error:.8g}'])
    return rows


@cache
def project_files(variant):
    banks = VARIANTS.get(variant)
    if banks is None:
        return {}
    files = source_files(CASE)
    header, points = files.pop('experiments/sepd.edi').decode().split('_data.intensity_meas_su\n')
    header = header.replace('()', '').replace('tof_jorgensen_von_dreele', 'tof_jorgensen')
    header = settings(header, RATES)
    positions = [line.split()[0] for line in points.splitlines() if line.strip()][::2]
    positions = [x for x in positions if FIRST_EXCLUDED <= float(x) <= LAST_USED]
    start = with_widths(header, ALWAYS_A_WIDTH).replace(
        '_excluded_region.end\n', f'_excluded_region.end\n1 0 {FIRST_USED:g}\n'
    )
    phase = files[STRUCTURE].decode()
    for name, (displacement, widths) in banks.items():
        rows = observed(header, positions, structure(phase, displacement), widths)
        text = start.replace('data_sepd', f'data_{name}', 1) + table(rows)
        files[f'experiments/{name}.edi'] = text.encode()
    files[STRUCTURE] = structure(phase, STARTING_DISPLACEMENT)
    if len(banks) > 1:
        weights = '\n'.join(f'{name} 0.5' for name in banks)
        files['analysis/analysis.edi'] = (
            '_edi.schema_version 3\n_fitting_mode.type joint\n'
            f'\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\n{weights}\n'
        ).encode()
    return files
