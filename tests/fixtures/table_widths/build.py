"""Generate compact synthetic scans for the table-width acceptance test (h5py and NumPy)."""

from pathlib import Path

import h5py
import numpy as np


def write_scan(path, count, offset, *, compressed=True):
    path.parent.mkdir(exist_ok=True)
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs.update(NX_class='NXentry', default='data')
        entry.create_dataset('definition', data='NXazint1d')
        data = entry.create_group('data')
        data.attrs.update(NX_class='NXdata', signal='I', axes=['.', 'two_theta'])
        axis = data.create_dataset('two_theta', data=np.arange(20, 52, dtype='f4'))
        axis.attrs['units'] = 'deg'
        points = np.arange(32, dtype='f4')
        levels = (offset + np.arange(count, dtype='f4') % 251)[:, None]
        options = {'compression': 'gzip', 'shuffle': True} if compressed else {}
        data.create_dataset('I', data=levels + points, **options)


if __name__ == '__main__':
    folder = Path(__file__).resolve().parent
    write_scan(folder / 'small' / 'width-small.h5', 1201, 100)
    write_scan(folder / 'large' / 'wide-measurements-for-an-independent-scan.h5', 4097, 500)
    write_scan(folder / 'series' / 'twelve-series.h5', 12, 100)
    write_scan(folder / 'series' / 'seven-series.h5', 7, 500, compressed=False)
