# SPDX-License-Identifier: BSD-3-Clause
"""Write the two-point series used by the loading gate without importing Edi."""

from pathlib import Path

import h5py


def write(path, counts, errors=None):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs.update(NX_class='NXentry', default='data')
        data = entry.create_group('data')
        data.attrs.update(NX_class='NXdata', axes=['.', 'tof'], signal='I')
        data.create_dataset('tof', data=[6000.0 + 100 * i for i in range(len(counts))]).attrs[
            'units'
        ] = 'us'
        data.create_dataset('I', data=[counts, counts], dtype='f8')
        if errors is None:
            # Unit normalization makes this the same measurement as the two-column text.
            entry.create_dataset('definition', data='NXazint1d')
            data.create_dataset('norm', data=[[1.0] * len(counts)] * 2)
        else:
            data.create_dataset('errors', data=[errors, errors])


if __name__ == '__main__':
    here = Path(__file__).parent
    write(
        here / 'measured.h5',
        [100, 144, 81, 64, 49, 36, 0, -6, 0, -5, 0, -4],
        [2, -3, -3, 0, 1e-14, 4, 2, 3, -1, -1, 0, 1e-14],
    )
    write(here / 'missing.h5', [100, 144, 81, 64, 49, 36, 0, -6])
