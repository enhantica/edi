"""PbSO4 as a Pawley phase in short ranges of the measured pattern, with every intensity free.

The values and the observations are those of the shipped example. A variant is named by its range
in degrees; one with `cell-widths` has the cell and the widths free as well.
"""

import re
from functools import cache

from tests.fixtures.assistant_sequence.held_intensities import CASE, two_theta
from tests.fixtures.assistant_sequence.sequence_rule_projects import source_files

# Reflections this far outside the range (degrees) are kept, since their peaks reach into it.
BELOW, ABOVE = 3, 4
CELL = re.compile(r'(_cell\.length_[abc] \S+)')
WIDTH = re.compile(r'(_instrument_profile\.(?:broad_gauss_[uv]|broad_lorentz_y) \S+)')
ALWAYS_FREE = re.compile(r'(_instrument_profile\.broad_gauss_w \S+|pbso4 \S+)')
VARIANTS = {
    '26-34': (26, 34, False),
    '40-65-cell-widths': (40, 65, True),
    '40-55-cell-widths': (40, 55, True),
    '42-48-cell-widths': (42, 48, True),
}


def setting(line, low, high, *, widths):
    """One line of the settings, free or not, or nothing for a reflection left out."""
    line = re.sub(r'\(\d*\)$', '', line)
    words = line.split()
    if len(words) == 5 and words[0] == 'pbso4':
        if not low - BELOW <= two_theta(words[1:4]) <= high + ABOVE:
            return None
        return f'{line}()'
    free = ALWAYS_FREE.fullmatch(line) or (widths and WIDTH.fullmatch(line))
    return f'{line}()' if free else line


@cache
def project_files(variant):
    if variant not in VARIANTS:
        return {}
    low, high, cell_and_widths = VARIANTS[variant]
    files = source_files(CASE)
    phase = re.sub(r'\(\d+\)', '', files['structures/pbso4.edi'].decode())
    if cell_and_widths:
        phase = CELL.sub(r'\1()', phase)
    files['structures/pbso4.edi'] = phase.encode()
    header, points = files['experiments/lab.edi'].decode().split('_data.intensity_meas_su\n', 1)
    lines = [setting(line, low, high, widths=cell_and_widths) for line in header.splitlines()]
    used = [p for p in points.splitlines() if p.strip() and low <= float(p.split()[0]) <= high]
    kept = [line for line in lines if line is not None]
    files['experiments/lab.edi'] = '\n'.join([
        *kept,
        '_data.intensity_meas_su',
        *used,
        '',
    ]).encode()
    return files
