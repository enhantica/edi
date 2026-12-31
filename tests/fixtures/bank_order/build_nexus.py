# SPDX-License-Identifier: BSD-3-Clause
"""Write authored NeXus banks with independent numbers and calibration."""

from pathlib import Path

import h5py


def write(path, banks):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs.update(NX_class='NXentry', default='data_bank2')
        instrument = entry.create_group('instrument')
        instrument.attrs['NX_class'] = 'NXinstrument'
        for number, angle, difc in banks:
            data = entry.create_group(f'data_bank{number}')
            data.attrs.update(NX_class='NXdata', axes='tof', signal='counts')
            data.create_dataset('tof', data=[2000.0, 2040.0, 2080.0]).attrs['units'] = 'us'
            data.create_dataset('counts', data=[100.0 + number, 140.0 + number, 121.0 + number])
            detector = instrument.create_group(f'bank{number}')
            detector.attrs['NX_class'] = 'NXdetector'
            if angle is not None:
                detector.create_dataset('polar_angle', data=angle).attrs['units'] = 'deg'
            if difc is not None:
                detector.create_dataset('difc', data=difc).attrs['units'] = 'us/angstrom'


if __name__ == '__main__':
    here = Path(__file__).parent
    write(here / 'angles.h5', [(2, 55.0, 5300.0), (7, 150.0, 3200.0), (10, 95.0, 4600.0)])
    write(here / 'difc.h5', [(2, None, 5300.0), (7, None, 3200.0), (10, None, 6600.0)])
    write(
        here / 'partial.h5',
        [(2, 25.0, 7300.0), (3, None, 3200.0), (7, 61.0, 3100.0), (10, None, 8100.0)],
    )
    write(
        here / 'partial-no-difc.h5',
        [(2, 25.0, 7300.0), (3, None, 3200.0), (7, 61.0, None), (10, None, 8100.0)],
    )
