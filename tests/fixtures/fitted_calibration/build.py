# SPDX-License-Identifier: BSD-3-Clause
"""Write a project and two NeXus files of two detector banks whose true DIFC is known by symmetry.

The structure has one reflection in range, at d = 3 angstrom. Each bank's counts are symmetric
about the time TZERO + DIFC * 3 of its true DIFC, and the grid and the weights are symmetric about
it too, so a fit of DIFC with a symmetric profile ends at that DIFC whatever the height and the
width are. The files state another DIFC, as a file written before a better calibration does.
"""

from math import exp
from pathlib import Path

import h5py

from tests.fixtures.bank_order.project import PHASE, SCHEMA, TYPE, WIDTHS

SPACING = 3.0
TRUE_DIFC = {1: 1003.0, 2: 2004.0}
ANGLES = {1: 60.0, 2: 150.0}
# What each file states: bank, DIFC, TZERO. The later files have twice and three times the counts.
# `one.h5` has the first bank alone.
FILES = {
    'first.h5': (1, [(1, 1000.0, 6.0), (2, 2000.0, -8.0)]),
    'later.h5': (2, [(1, 1006.0, 3.0), (2, 2011.0, -5.0)]),
    'third.h5': (3, [(1, 1009.0, 1.0), (2, 2017.0, -2.0)]),
    'one.h5': (1, [(1, 1000.0, 6.0)]),
}
TRUE_TZERO = {1: 6.0, 2: -8.0}


def write(path, factor, banks):
    with h5py.File(path, 'w', track_order=False) as archive:
        entry = archive.create_group('entry')
        entry.attrs.update(NX_class='NXentry', default=f'data_bank{banks[0][0]}')
        instrument = entry.create_group('instrument')
        instrument.attrs['NX_class'] = 'NXinstrument'
        for number, difc, tzero in banks:
            centre = TRUE_TZERO[number] + SPACING * TRUE_DIFC[number]
            steps = [5.0 * (i - 20) for i in range(41)]
            peak = [round(40 + 900 * exp(-((step / 12) ** 2) / 2)) for step in steps]
            data = entry.create_group(f'data_bank{number}')
            data.attrs.update(NX_class='NXdata', axes='tof', signal='counts')
            data.create_dataset('tof', data=[centre + step for step in steps]).attrs['units'] = (
                'us'
            )
            data.create_dataset('counts', data=[float(factor * count) for count in peak])
            detector = instrument.create_group(f'bank{number}')
            detector.attrs['NX_class'] = 'NXdetector'
            for name, value, unit in (
                ('polar_angle', ANGLES[number], 'deg'),
                ('difc', difc, 'us/angstrom'),
                ('tzero', tzero, 'us'),
            ):
                detector.create_dataset(name, data=value).attrs['units'] = unit


def project_files():
    """A structure and one time-of-flight experiment that has no data yet."""
    return {
        'project.edi': SCHEMA,
        'structures/silicon.edi': PHASE,
        'experiments/pulse.edi': (
            f'data_pulse\n{SCHEMA}{TYPE}{WIDTHS}'
            '_instrument.setup_twotheta_bank 90\n_instrument.calib_d_to_tof_linear 1500\n'
            '_instrument.calib_d_to_tof_offset 0\n_instrument.calib_d_to_tof_quadratic 0\n'
            '_background.type polynomial\n_background.origin 3000\n'
            'loop_\n_background.id\n_background.order\n_background.coef\nconstant 0 40\n'
            'loop_\n_linked_structure.structure_id\n_linked_structure.scale\nsilicon 1\n'
        ),
        'analysis/analysis.edi': f'{SCHEMA}_fitting_mode.type single\n',
    }


if __name__ == '__main__':
    here = Path(__file__).parent
    for name, (factor, banks) in FILES.items():
        write(here / name, factor, banks)
    for name, text in project_files().items():
        target = here / 'project' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding='utf-8')
