"""Count the reflections each loop file's table lists, without edi or crysta.

The table lists a reflection and its opposite as one row, where the WISH files have two, and leaves
out the reflections the space group makes absent, which the Co2SiO4 and silicon files still hold
with F = 0. gemmi gives the symmetry and its absences; the cell, the instrument and the included
points come from the same file the app opens. The range is crysta's: the included points, with
2 degrees of margin in theta for a constant wavelength and none for time of flight.

    python -m tests.fixtures.e04_t2.reflections [--check]
"""

import argparse
import json
import math
import re
from pathlib import Path

import gemmi

from tests.fixtures import wish_banks

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).parent
MARGIN = 2.0


def number(text, item, default=0.0):
    found = re.search(rf'^{re.escape(item)}\s+([^\s(]+)', text, re.MULTILINE)
    return float(found[1]) if found else default


def included(text):
    """Return whether the pattern is a time-of-flight one and the ends of its included points."""
    lines = iter(text.split('_data.', 1)[1].splitlines())
    columns = [next(lines).strip()]
    points = []
    for line in lines:
        if line.startswith('_data.'):
            columns.append(line.strip().removeprefix('_data.'))
        elif not line.strip():
            break
        else:
            points.append(line.split())
    status = columns.index('calc_status')
    axis = next(name for name in columns if name in {'two_theta', 'time_of_flight'})
    place = columns.index(axis)
    values = [float(point[place]) for point in points if point[status] == 'incl']
    return axis == 'time_of_flight', min(values), max(values)


def spacings(text):
    """Return the smallest and the largest d of the list."""
    flight, first, last = included(text)
    if flight:
        offset, linear, quadratic = (
            number(text, f'_instrument.calib_d_to_tof_{term}')
            for term in ('offset', 'linear', 'quadratic')
        )

        def spacing(time):
            if not quadratic:
                return (time - offset) / linear
            root = math.sqrt(linear**2 + 4 * quadratic * (time - offset))
            return (root - linear) / (2 * quadratic)

        return spacing(first), spacing(last)
    zero = number(text, '_instrument.calib_twotheta_offset')
    half = number(text, '_instrument.setup_wavelength') / 2
    low, high = ((end - zero) / 2 + side for end, side in ((first, -MARGIN), (last, MARGIN)))
    return half / math.sin(math.radians(high)), half / math.sin(math.radians(low))


def count(source):
    """Return the number of reflections, one for each Laue orbit that is not absent."""
    text = wish_banks.read_source(ROOT / source).decode()
    structure = re.search(r'^_linked_structure\.scale\n(?:_.*\n)*"?(\w+)', text, re.MULTILINE)[1]
    model = (ROOT / source).parents[1] / 'structures' / f'{structure}.edi'
    crystal = model.read_text(encoding='utf-8')
    name = re.search(r'^_space_group\.name_h_m\s+"(.*)"', crystal, re.MULTILINE)[1]
    setting = re.search(r'^_space_group\.coord_system_code\s+(\S+)', crystal, re.MULTILINE)[1]
    group = gemmi.find_spacegroup_by_name(f'{name}:{setting}') or gemmi.find_spacegroup_by_name(
        name
    )
    a = number(crystal, '_cell.length_a')
    cell = gemmi.UnitCell(
        a,
        *(number(crystal, f'_cell.length_{axis}', a) for axis in 'bc'),
        *(number(crystal, f'_cell.angle_{angle}', 90) for angle in ('alpha', 'beta', 'gamma')),
    )
    return len(gemmi.make_miller_array(cell, group, *spacings(text)))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    loops = json.loads((HERE / 'loops.json').read_text(encoding='utf-8'))['loops']
    files = [loop['file'] for loop in loops if loop['category'] == 'refln']
    text = json.dumps({file: count(file) for file in files}, indent=2) + '\n'
    if args.check:
        assert (HERE / 'reflections.json').read_text(encoding='utf-8') == text, (
            'The stored numbers of reflections are those of the files'
        )
    else:
        (HERE / 'reflections.json').write_text(text, encoding='utf-8')


if __name__ == '__main__':
    main()
